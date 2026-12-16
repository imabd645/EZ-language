#ifndef EZITERATOR_H
#define EZITERATOR_H

#include "runtime/objects/EZDictionary.h"
#include "runtime/objects/EZTuple.h"
#include "runtime/objects/EZArray.h"
#include "runtime/Utf8.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

struct EZIterator {
    enum class Kind {
        ARRAY,
        RANGE,
        TUPLE,
        STRING,
        DICTIONARY_KEYS,
        DICTIONARY_ITEMS,
        CLASS_VALUES,
        CLASS_ITEMS
    };

    enum class NextStatus {
        ITEM,
        END,
        MODIFIED
    };

    Kind kind;
    Value source;
    size_t index = 0;
    size_t stringOffset = 0;
    std::shared_ptr<std::string> stringSource;
    EZDictionary::IterationCursor dictionaryCursor;
    std::vector<std::pair<std::string, Value>> classEntries;

    // Loop iterators live in the compiler's hidden `<iter>` local and are touched
    // by one thread, so next() takes no lock for them. Whenever an iterator that
    // already exists as a Value is consumed (MAKE_ITERATOR on an iterator, or
    // .next()/.iter() called on one) it is marked shared, and from then on next()
    // is serialized so tasks on different threads cannot corrupt index/cursor.
    std::atomic<bool> shared{false};
    std::mutex nextMutex;
    void markShared() { shared.store(true, std::memory_order_release); }

    EZIterator(Kind kind, Value source)
        : kind(kind), source(std::move(source)) {
        if (kind == Kind::STRING) stringSource = this->source.asStringPtr();
        if ((kind == Kind::DICTIONARY_KEYS || kind == Kind::DICTIONARY_ITEMS) && this->source.isDictionary()) {
            dictionaryCursor.expectedVersion = this->source.asDictionaryPtr()->getModificationVersion();
        }
    }

    NextStatus next(Value& value) {
        if (shared.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lock(nextMutex);
            return nextUnlocked(value);
        }
        return nextUnlocked(value);
    }

    NextStatus nextUnlocked(Value& value) {
        switch (kind) {
            case Kind::ARRAY:
            case Kind::RANGE: {
                const auto& array = *std::get<Value::ArrayPtr>(source.m_data);
                if (!array.tryGet(index, value)) return NextStatus::END;
                ++index;
                return NextStatus::ITEM;
            }
            case Kind::TUPLE: {
                const auto& tuple = *std::get<Value::TuplePtr>(source.m_data);
                if (!tuple.tryGet(index, value)) return NextStatus::END;
                ++index;
                return NextStatus::ITEM;
            }
            case Kind::STRING: {
                const std::string& text = *stringSource;
                if (stringOffset >= text.size()) return NextStatus::END;
                size_t charLength = ez_utf8::seqLen(static_cast<unsigned char>(text[stringOffset]));
                if (charLength > text.size() - stringOffset ||
                    !ez_utf8::validAt(text, stringOffset, charLength)) {
                    charLength = 1;
                }
                value = Value(text.substr(stringOffset, charLength));
                stringOffset += charLength;
                return NextStatus::ITEM;
            }
            case Kind::DICTIONARY_KEYS:
            case Kind::DICTIONARY_ITEMS: {
                std::string key;
                Value item;
                auto status = std::get<Value::DictionaryPtr>(source.m_data)->nextEntry(dictionaryCursor, key, item);
                if (status == EZDictionary::IterationStatus::MODIFIED) return NextStatus::MODIFIED;
                if (status == EZDictionary::IterationStatus::END) return NextStatus::END;
                value = kind == Kind::DICTIONARY_KEYS
                    ? Value(key)
                    : Value::makeArray({Value(key), item});
                return NextStatus::ITEM;
            }
            case Kind::CLASS_VALUES:
            case Kind::CLASS_ITEMS: {
                if (index >= classEntries.size()) return NextStatus::END;
                const auto& entry = classEntries[index++];
                value = kind == Kind::CLASS_VALUES
                    ? entry.second
                    : Value::makeArray({Value(entry.first), entry.second});
                return NextStatus::ITEM;
            }
        }
        return NextStatus::END;
    }

    void traverse(const ValueVisitor& visit) const {
        visit(source);
        for (const auto& entry : classEntries) visit(entry.second);
    }

    void clear() {
        std::vector<Value*> children{&source};
        children.reserve(classEntries.size() + 1);
        for (auto& entry : classEntries) children.push_back(&entry.second);
        ezIterativelyReleaseChildren(std::move(children));
        classEntries.clear();
        stringSource.reset();
    }
};

#endif
