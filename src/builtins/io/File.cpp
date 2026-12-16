#include "runtime/objects/EZObjects.h"
#include "builtins/Builtins.h"
#include "runtime/RuntimeContext.h"
#include "runtime/EZFuture.h"
#include "runtime/Utf8.h"
#include "eventloop/EventLoop.h"
#include "gc/CycleCollector.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include "runtime/SecurityPolicy.h"
#include <filesystem>
#include <vector>
#include <atomic>
#include <condition_variable>
#include <cstdint>


// which closes the handle -- so an unreferenced File now closes itself.
static std::mutex g_fileMtx;

// Async operations on one File must run in the order they were issued. The
// threadpool runs queued jobs on several threads, so a plain mutex kept them from
// overlapping but not from reordering (300 unawaited writeLine calls landed with
// lines out of order). Each operation takes a ticket when it is issued and waits
// for its turn on the worker thread.
struct FileIoOrder {
    // `m` is held by the worker for the whole of its job (so it also excludes
    // other users of the stream, e.g. fetch() streaming into the File), which
    // means the issuing thread must never take it. Tickets are therefore handed
    // out from a lock-free counter; `m` only guards `serving` for the cv.
    std::mutex m;
    std::condition_variable cv;
    std::atomic<uint64_t> next{0};
    uint64_t serving = 0;
};

struct FileStreamEntry {
    std::shared_ptr<std::fstream> stream;
    std::shared_ptr<FileIoOrder>   ioMutex;
    std::weak_ptr<EZInstance>     owner;   // expires when the File is collected
};
static std::unordered_map<EZInstance*, FileStreamEntry> g_fileStreams;

// Drop entries whose File instance no longer exists. Called on open, so the
// table is bounded by the number of files actually still reachable.
static void reapDeadStreams_locked() {
    for (auto it = g_fileStreams.begin(); it != g_fileStreams.end(); ) {
        if (it->second.owner.expired()) it = g_fileStreams.erase(it);
        else                            ++it;
    }
}

static void storeStream(const std::shared_ptr<EZInstance>& inst,
                        std::shared_ptr<std::fstream> fs) {
    std::lock_guard<std::mutex> lk(g_fileMtx);
    // Reap first: this also removes any stale entry sitting on a recycled
    // address, so the insert below cannot inherit a dead file's stream.
    reapDeadStreams_locked();
    g_fileStreams[inst.get()] = FileStreamEntry{ std::move(fs), std::make_shared<FileIoOrder>(), inst };
}

static std::shared_ptr<std::fstream> getStream(EZInstance* inst,
                                               std::shared_ptr<FileIoOrder>* outMtx = nullptr) {
    std::lock_guard<std::mutex> lk(g_fileMtx);
    auto it = g_fileStreams.find(inst);
    if (it == g_fileStreams.end()) return nullptr;
    // A live caller holds the instance, so an expired owner here means the entry
    // is stale from a recycled address rather than this file's.
    if (it->second.owner.expired()) {
        g_fileStreams.erase(it);
        return nullptr;
    }
    if (outMtx) *outMtx = it->second.ioMutex;
    return it->second.stream;
}

// Reads up to n bytes in 1 MiB steps. Allocating n bytes up front made read(1e12)
// throw bad_alloc, and read(1 GiB) of a tiny file allocate a gigabyte.
static std::string readUpTo(std::istream& in, size_t n) {
    std::string out;
    const size_t chunk = 1u << 20;
    while (out.size() < n) {
        const size_t want = std::min(chunk, n - out.size());
        const size_t old = out.size();
        out.resize(old + want);
        in.read(&out[old], static_cast<std::streamsize>(want));
        const size_t got = static_cast<size_t>(in.gcount());
        out.resize(old + got);
        if (got < want) break;
    }
    return out;
}

// tellg() fails (returns -1) whenever eofbit/failbit is set -- which is exactly
// the state after reading to the end. Ask the buffer instead: it does not depend
// on the stream's error state and reports the position shared by get and put.
static long long streamTell(std::fstream& s) {
    return static_cast<long long>(s.rdbuf()->pubseekoff(0, std::ios::cur));
}

static bool isFileAsync(const std::shared_ptr<EZInstance>& inst) {
    Value v = inst->getProperty("_async");
    return v.isBool() && v.asBool();
}

static Value runFileAsync(std::shared_ptr<std::fstream> fs,
                          std::shared_ptr<FileIoOrder> ioMutex,
                          std::function<Value(std::fstream&)> workFn) {
    auto fut = std::make_shared<EZFuture>();
    EventLoop::instance().retain();

    struct FileWork {
        uv_work_t req;
        std::shared_ptr<std::fstream> fs;
        std::shared_ptr<FileIoOrder> ioMutex;
        uint64_t ticket = 0;
        std::function<Value(std::fstream&)> workFn;
        std::shared_ptr<EZFuture> fut;
        Value result;
        std::string error;
    };
    auto* work = new FileWork();
    work->req.data = work;
    work->fs = std::move(fs);
    work->ioMutex = std::move(ioMutex);
    work->ticket = work->ioMutex->next.fetch_add(1);
    work->workFn = std::move(workFn);
    work->fut = fut;

    EventLoop::instance().pushTask([work]() {
        uv_queue_work(
            EventLoop::instance().getLoop(),
            &work->req,
            [](uv_work_t* req) {
                auto* w = static_cast<FileWork*>(req->data);
                try {
                    std::unique_lock<std::mutex> lk(w->ioMutex->m);
                    w->ioMutex->cv.wait(lk, [w]{ return w->ioMutex->serving == w->ticket; });
                    struct Done { FileWork* w; ~Done() { w->ioMutex->serving++; w->ioMutex->cv.notify_all(); } } done{w};
                    w->result = w->workFn(*w->fs);
                } catch (const std::exception& e) {
                    w->error = e.what();
                } catch (...) {
                    w->error = "Unknown async File error";
                }
            },
            [](uv_work_t* req, int status) {
                auto* w = static_cast<FileWork*>(req->data);
                if (status < 0) {
                    w->fut->setError("File async libuv error");
                } else if (!w->error.empty()) {
                    w->fut->setError(w->error);
                } else {
                    w->fut->set(w->result);
                }
                EventLoop::instance().release();
                delete w;
            });
    });
    return Value::makeFuture(fut);
}

static void removeStream(EZInstance* inst) {
    std::lock_guard<std::mutex> lk(g_fileMtx);
    g_fileStreams.erase(inst);
}

// Release the handles of every File that has been collected.
//
// Reaping on open alone is not enough: a program that drops its last File and
// never opens another would hold that OS handle until it did. gc_collect()
// calls this so there is an explicit, predictable way to release them --
// "collect frees resources" being the reasonable expectation.
void ezReapDeadFileStreams() {
    std::lock_guard<std::mutex> lk(g_fileMtx);
    reapDeadStreams_locked();
}

bool ezGetFileStream(const std::shared_ptr<EZInstance>& inst,
                     std::shared_ptr<std::fstream>& outFs,
                     std::shared_ptr<std::mutex>& outMutex) {
    std::shared_ptr<FileIoOrder> order;
    outFs = getStream(inst.get(), &order);
    if (!outFs || !order) return false;
    // Aliasing ctor: callers (Net.cpp) keep a std::mutex handle, while the
    // FileIoOrder that owns it stays alive. The async worker holds order->m for
    // the whole job, so locking it still excludes in-flight File operations.
    outMutex = std::shared_ptr<std::mutex>(order, &order->m);
    return true;
}
void registerFileBuiltins(RuntimeContext& interp) {
auto fileClass = std::make_shared<EZClass>("File");
    CycleCollector::instance().track(fileClass, ValueType::CLASS);

    // File.init(path, mode[, async])
    // mode: "r" = read, "w" = write, "a" = append
    //       "rb"/"wb"/"ab" = binary variants
    // async: optional bool (default false); when true, I/O methods return Futures
    fileClass->setMethod("init", Value::makeNativeFunction("init", -1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto instance = args[0].asInstance();
            if (args.size() < 3 || args.size() > 4) {
                interp.throwException("TypeError", "File() expects 2 or 3 arguments (path, mode[, async])", 0, "");
                return Value();
            }
            if (!args[1].isString()) {
                interp.throwException("TypeError", "File() expects string path as first argument", 0, "");
                return Value();
            }
            if (!args[2].isString()) {
                interp.throwException("TypeError", "File() expects string mode as second argument", 0, "");
                return Value();
            }
            bool isAsync = false;
            if (args.size() == 4) {
                if (!args[3].isBool()) {
                    interp.throwException("TypeError", "File() expects boolean async flag as third argument", 0, "");
                    return Value();
                }
                isAsync = args[3].asBool();
            }

            std::string path = args[1].asString();
            std::string mode = args[2].asString();

            if (mode == "r" || mode == "rb") {
                if (!SecurityPolicy::checkRead(interp, path)) return Value();
            } else {
                if (!SecurityPolicy::checkWrite(interp, path)) return Value();
            }

            std::ios::openmode flags = static_cast<std::ios::openmode>(0);
            if (mode == "r") {
                flags = std::ios::in;
            } else if (mode == "w") {
                flags = std::ios::out | std::ios::trunc;
            } else if (mode == "a") {
                flags = std::ios::out | std::ios::app;
            } else if (mode == "rb") {
                flags = std::ios::in | std::ios::binary;
            } else if (mode == "wb") {
                flags = std::ios::out | std::ios::trunc | std::ios::binary;
            } else if (mode == "ab") {
                flags = std::ios::out | std::ios::app | std::ios::binary;
            } else if (mode == "rw") {
                flags = std::ios::in | std::ios::out;
            } else {
                interp.throwException("ValueError",
                    "File() invalid mode '" + mode + "'. Expected 'r','w','a','rb','wb','ab', or 'rw'", 0, "");
                return Value();
            }

            // Always open in binary mode so the C runtime does not silently
            // translate newlines. On Windows text mode libstdc++'s stream
            // position tracking gets out of sync after read() on files with
            // CRLF (File.tell() returned 470 instead of 4), and mixed
            // seek/read/write on "rw" files drifted. Line endings are handled
            // consistently across platforms instead (LF on write, trailing
            // CR stripped by readLine for files authored with CRLF).
            flags |= std::ios::binary;
            auto fs = std::make_shared<std::fstream>(path, flags);
            if (!fs->is_open()) {
                interp.throwException("FileNotFoundError",
                    "Could not open file '" + path + "' with mode '" + mode + "'", 0, "");
                return Value();
            }

            // Store the stream handle and metadata on the instance
            // Pass the shared_ptr, not the raw pointer: the table keeps a weak
            // reference so it can tell when this File has been collected.
            storeStream(instance, fs);
            instance->setProperty("_path", Value(path));
            instance->setProperty("_mode", Value(mode));
            instance->setProperty("_open", Value(true));
            instance->setProperty("_async", Value(isAsync));
            return args[0];
        }));

    // File.readLine() -> string | nil (or Future in async mode)
    // Reads one line (without trailing newline).  Returns nil at EOF.
    fileClass->setMethod("readLine", Value::makeNativeFunction("readLine", 0,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto instance = args[0].asInstance();
            std::shared_ptr<FileIoOrder> ioMtx;
            auto fs = getStream(instance.get(), &ioMtx);
            if (!fs || !fs->is_open()) {
                interp.throwException("ValueError", "readLine() called on a closed File", 0, "");
                return Value();
            }
            std::string mode = instance->getProperty("_mode").toString();
            if (mode == "w" || mode == "wb" || mode == "a" || mode == "ab") {
                interp.throwException("ValueError", "readLine() called on a File opened in mode '" + mode + "' (not open for reading)", 0, "");
                return Value();
            }
            if (isFileAsync(instance)) {
                return runFileAsync(fs, ioMtx, [](std::fstream& s) -> Value {
                    std::string line;
                    if (std::getline(s, line)) {
                        if (!line.empty() && line.back() == '\r') line.pop_back();
                        return Value(line);
                    }
                    return Value();
                });
            }
            std::string line;
            if (std::getline(*fs, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                return Value(line);
            }
            return Value(); // nil at EOF
        }));

    // File.read(n) -> string (or Future in async mode)
    // Reads up to n bytes.  Returns empty string at EOF.
    fileClass->setMethod("read", Value::makeNativeFunction("read", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto instance = args[0].asInstance();
            std::shared_ptr<FileIoOrder> ioMtx;
            auto fs = getStream(instance.get(), &ioMtx);
            if (!fs || !fs->is_open()) {
                interp.throwException("ValueError", "read() called on a closed File", 0, "");
                return Value();
            }
            if (!args[1].isNumber()) {
                interp.throwException("TypeError", "File.read() expects integer byte count", 0, "");
                return Value();
            }
            std::string mode = instance->getProperty("_mode").toString();
            if (mode == "w" || mode == "wb" || mode == "a" || mode == "ab") {
                interp.throwException("ValueError", "read() called on a File opened in mode '" + mode + "' (not open for reading)", 0, "");
                return Value();
            }
            const double requested = args[1].asNumber();
            if (requested != requested || requested < 0) {
                interp.throwException("ValueError", "File.read() byte count must be non-negative", 0, "");
                return Value();
            }
            const size_t n = requested >= 1.8e19 ? SIZE_MAX : static_cast<size_t>(requested);
            if (isFileAsync(instance)) {
                return runFileAsync(fs, ioMtx, [n](std::fstream& s) -> Value {
                    return Value(readUpTo(s, n));
                });
            }
            return Value(readUpTo(*fs, n));
        }));

    // File.readAll() -> string (or Future in async mode)
    // Reads the entire remaining content.  Use with caution on large files.
    fileClass->setMethod("readAll", Value::makeNativeFunction("readAll", 0,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto instance = args[0].asInstance();
            std::shared_ptr<FileIoOrder> ioMtx;
            auto fs = getStream(instance.get(), &ioMtx);
            if (!fs || !fs->is_open()) {
                interp.throwException("ValueError", "readAll() called on a closed File", 0, "");
                return Value();
            }
            std::string mode = instance->getProperty("_mode").toString();
            if (mode == "w" || mode == "wb" || mode == "a" || mode == "ab") {
                interp.throwException("ValueError", "readAll() called on a File opened in mode '" + mode + "' (not open for reading)", 0, "");
                return Value();
            }
            if (isFileAsync(instance)) {
                return runFileAsync(fs, ioMtx, [](std::fstream& s) -> Value {
                    return Value(readUpTo(s, SIZE_MAX));
                });
            }
            // readUpTo() reads through the stream, so eof() reports true after.
            return Value(readUpTo(*fs, SIZE_MAX));
        }));

    // File.write(data) -> true (or Future in async mode)
    fileClass->setMethod("write", Value::makeNativeFunction("write", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto instance = args[0].asInstance();
            std::shared_ptr<FileIoOrder> ioMtx;
            auto fs = getStream(instance.get(), &ioMtx);
            if (!fs || !fs->is_open()) {
                interp.throwException("ValueError", "write() called on a closed File", 0, "");
                return Value();
            }
            if (!args[1].isString()) {
                interp.throwException("TypeError", "File.write() expects string data", 0, "");
                return Value();
            }
            std::string mode = instance->getProperty("_mode").toString();
            if (mode == "r" || mode == "rb") {
                interp.throwException("ValueError", "write() called on a File opened in mode '" + mode + "' (not open for writing)", 0, "");
                return Value();
            }
            std::string data = args[1].asString();
            if (isFileAsync(instance)) {
                return runFileAsync(fs, ioMtx, [data = std::move(data)](std::fstream& s) -> Value {
                    s << data;
                    return Value(true);
                });
            }
            *fs << data;
            return Value(true);
        }));

    // File.writeLine(data) -> true (or Future in async mode)
    fileClass->setMethod("writeLine", Value::makeNativeFunction("writeLine", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto instance = args[0].asInstance();
            std::shared_ptr<FileIoOrder> ioMtx;
            auto fs = getStream(instance.get(), &ioMtx);
            if (!fs || !fs->is_open()) {
                interp.throwException("ValueError", "writeLine() called on a closed File", 0, "");
                return Value();
            }
            if (!args[1].isString()) {
                interp.throwException("TypeError", "File.writeLine() expects string data", 0, "");
                return Value();
            }
            std::string mode = instance->getProperty("_mode").toString();
            if (mode == "r" || mode == "rb") {
                interp.throwException("ValueError", "writeLine() called on a File opened in mode '" + mode + "' (not open for writing)", 0, "");
                return Value();
            }
            std::string data = args[1].asString();
            if (isFileAsync(instance)) {
                return runFileAsync(fs, ioMtx, [data = std::move(data)](std::fstream& s) -> Value {
                    s << data << "\n";
                    return Value(true);
                });
            }
            *fs << data << "\n";
            return Value(true);
        }));

    // File.seek(offset) -> true (or Future in async mode)
    fileClass->setMethod("seek", Value::makeNativeFunction("seek", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto instance = args[0].asInstance();
            std::shared_ptr<FileIoOrder> ioMtx;
            auto fs = getStream(instance.get(), &ioMtx);
            if (!fs || !fs->is_open()) {
                interp.throwException("ValueError", "seek() called on a closed File", 0, "");
                return Value();
            }
            if (!args[1].isNumber()) {
                interp.throwException("TypeError", "File.seek() expects integer offset", 0, "");
                return Value();
            }
            auto offset = static_cast<std::streamoff>(args[1].asNumber());
            if (isFileAsync(instance)) {
                return runFileAsync(fs, ioMtx, [offset](std::fstream& s) -> Value {
                    s.clear();
                    s.seekg(offset, std::ios::beg);
                    s.seekp(offset, std::ios::beg);
                    return Value(true);
                });
            }
            fs->clear();
            fs->seekg(offset, std::ios::beg);
            fs->seekp(offset, std::ios::beg);
            return Value(true);
        }));

    // File.tell() -> integer (or Future in async mode)
    fileClass->setMethod("tell", Value::makeNativeFunction("tell", 0,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto instance = args[0].asInstance();
            std::shared_ptr<FileIoOrder> ioMtx;
            auto fs = getStream(instance.get(), &ioMtx);
            if (!fs || !fs->is_open()) {
                interp.throwException("ValueError", "tell() called on a closed File", 0, "");
                return Value();
            }
            if (isFileAsync(instance)) {
                return runFileAsync(fs, ioMtx, [](std::fstream& s) -> Value {
                    return Value(streamTell(s));
                });
            }
            return Value(streamTell(*fs));
        }));

    // File.isOpen() -> bool
    fileClass->setMethod("isOpen", Value::makeNativeFunction("isOpen", 0,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto instance = args[0].asInstance();
            auto fs = getStream(instance.get());
            return Value(fs != nullptr && fs->is_open());
        }));

    // File.close()
    fileClass->setMethod("close", Value::makeNativeFunction("close", 0,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto instance = args[0].asInstance();
            std::shared_ptr<FileIoOrder> ioMtx;
            auto fs = getStream(instance.get(), &ioMtx);
            if (isFileAsync(instance) && fs) {
                removeStream(instance.get());
                instance->setProperty("_open", Value(false));
                return runFileAsync(fs, ioMtx, [](std::fstream& s) -> Value {
                    if (s.is_open()) s.close();
                    return Value(true);
                });
            }
            if (fs && fs->is_open()) {
                fs->close();
            }
            removeStream(instance.get());
            instance->setProperty("_open", Value(false));
            return Value(true);
        }));

    // File.eof() -> bool
    fileClass->setMethod("eof", Value::makeNativeFunction("eof", 0,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto instance = args[0].asInstance();
            auto fs = getStream(instance.get());
            if (!fs || !fs->is_open()) {
                return Value(true); // Closed file is at EOF
            }
            return Value(fs->eof());
        }));

    // File.flush() -> true (or Future in async mode)
    fileClass->setMethod("flush", Value::makeNativeFunction("flush", 0,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto instance = args[0].asInstance();
            std::shared_ptr<FileIoOrder> ioMtx;
            auto fs = getStream(instance.get(), &ioMtx);
            if (!fs || !fs->is_open()) {
                interp.throwException("ValueError", "flush() called on a closed File", 0, "");
                return Value();
            }
            if (isFileAsync(instance)) {
                return runFileAsync(fs, ioMtx, [](std::fstream& s) -> Value {
                    s.flush();
                    return Value(true);
                });
            }
            fs->flush();
            return Value(true);
        }));

    // File.size() -> integer (or Future in async mode)
    fileClass->setMethod("size", Value::makeNativeFunction("size", 0,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto instance = args[0].asInstance();
            std::shared_ptr<FileIoOrder> ioMtx;
            auto fs = getStream(instance.get(), &ioMtx);
            if (!fs || !fs->is_open()) {
                interp.throwException("ValueError", "size() called on a closed File", 0, "");
                return Value();
            }
            std::string filePath = instance->getProperty("_path").asString();
            if (isFileAsync(instance)) {
                return runFileAsync(fs, ioMtx, [filePath](std::fstream& s) -> Value {
                    s.flush();
                    std::error_code ec;
                    auto sz = std::filesystem::file_size(std::filesystem::u8path(filePath), ec);
                    if (ec) {
                        throw std::runtime_error("Could not determine size of '" + filePath + "': " + ec.message());
                    }
                    return Value(static_cast<long long>(sz));
                });
            }
            // Appending streams keep the put pointer at the end but the get
            // pointer at 0, so measure on disk rather than trusting either.
            fs->flush();
            std::error_code ec;
            auto sz = std::filesystem::file_size(
                std::filesystem::u8path(filePath), ec);
            if (ec) {
                interp.throwException("IOError",
                    "Could not determine size of '" + filePath +
                    "': " + ec.message(), 0, "");
                return Value();
            }
            return Value(static_cast<long long>(sz));
        }));

    // ── Path-level operations ──────────────────────────────────────────────
    // Static, because they act on a path rather than an open handle. Log
    // rotation needs all three: check the file exists, rename it aside, drop
    // the oldest generation.

    // File.exists(path) -> bool
    fileClass->setStaticMember("exists", Value::makeNativeFunction("exists", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (args.empty() || !args[0].isString()) {
                interp.throwException("TypeError", "File.exists() expects a string path", 0, "");
                return Value();
            }
            std::error_code ec;
            return Value(std::filesystem::exists(std::filesystem::u8path(args[0].asString()), ec));
        }));

    // File.remove(path) -> bool   (alias: File.delete)
    // Returns false when the path was already absent, so cleanup code does not
    // have to guard the call. A permission failure still throws.
    auto removeFn = Value::makeNativeFunction("remove", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (args.empty() || !args[0].isString()) {
                interp.throwException("TypeError", "File.remove() expects a string path", 0, "");
                return Value();
            }
            const std::string path = args[0].asString();
            std::error_code ec;
            bool removed = std::filesystem::remove(std::filesystem::u8path(path), ec);
            if (ec) {
                interp.throwException("IOError",
                    "Could not delete '" + path + "': " + ec.message(), 0, "");
                return Value();
            }
            return Value(removed);
        });
    fileClass->setStaticMember("remove", removeFn);
    fileClass->setStaticMember("delete", removeFn);

    // File.rename(from, to) -> true
    // Replaces `to` if it already exists, which is what rotation wants.
    fileClass->setStaticMember("rename", Value::makeNativeFunction("rename", 2,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (args.size() < 2 || !args[0].isString() || !args[1].isString()) {
                interp.throwException("TypeError", "File.rename() expects two string paths", 0, "");
                return Value();
            }
            const std::string from = args[0].asString();
            const std::string to   = args[1].asString();
            std::error_code ec;
            std::filesystem::rename(std::filesystem::u8path(from),
                                    std::filesystem::u8path(to), ec);
            if (ec) {
                interp.throwException("IOError",
                    "Could not rename '" + from + "' to '" + to + "': " + ec.message(), 0, "");
                return Value();
            }
            return Value(true);
        }));

    // File.size(path) -> integer
    fileClass->setStaticMember("size", Value::makeNativeFunction("size", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (args.empty() || !args[0].isString()) {
                interp.throwException("TypeError", "File.size() expects a string path", 0, "");
                return Value();
            }
            const std::string path = args[0].asString();
            std::error_code ec;
            auto sz = std::filesystem::file_size(std::filesystem::u8path(path), ec);
            if (ec) {
                interp.throwException("IOError",
                    "Could not determine size of '" + path + "': " + ec.message(), 0, "");
                return Value();
            }
            return Value(static_cast<long long>(sz));
        }));

    interp.defineGlobal("File", Value(fileClass));
}
