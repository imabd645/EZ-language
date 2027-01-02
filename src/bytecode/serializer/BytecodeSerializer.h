#ifndef BYTECODE_SERIALIZER_H
#define BYTECODE_SERIALIZER_H

#include "bytecode/Bytecode.h"
#include <iostream>
#include <vector>
#include <string>
#include <memory>

class BytecodeSerializer {
public:
    // `requirement` is the `#ez-version` version constraint the program was written
    // for (e.g. "^5.6"; empty = none). It is stored in the version header together
    // with the version of the compiler that produced the file.
    static void serialize(const std::shared_ptr<BytecodeFunction>& func, const std::vector<std::string>& globalSlotNames, std::ostream& out, const std::string& requirement = "");

    // Throws std::runtime_error on a corrupt file, an unsupported format, or --
    // when `enforceVersion` is true -- a version requirement this interpreter
    // does not satisfy. The requirement is checked right after the header,
    // before any of the bytecode body is read.
    static std::shared_ptr<BytecodeFunction> deserialize(std::istream& in, std::vector<std::string>& outGlobalSlotNames, bool enforceVersion = true);

private:
    static void writeString(const std::string& str, std::ostream& out);
    static std::string readString(std::istream& in);

    static void writeChunk(const Chunk& chunk, std::ostream& out);
    static void readChunk(Chunk& chunk, std::istream& in);

    static void writeFunction(const std::shared_ptr<BytecodeFunction>& func, std::ostream& out);
    static std::shared_ptr<BytecodeFunction> readFunction(std::istream& in, int depth, bool extended);
};

#endif // BYTECODE_SERIALIZER_H
