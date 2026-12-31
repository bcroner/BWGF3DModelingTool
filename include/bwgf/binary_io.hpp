#pragma once
#include <cstdint>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace bwgf {

// All supported targets (x86-64, arm64) are little-endian, as are the BDB1 and GLB formats.
class ByteWriter {
public:
    std::vector<uint8_t> bytes;
    template <class T> void Put(const T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        const auto* p = reinterpret_cast<const uint8_t*>(&v);
        bytes.insert(bytes.end(), p, p + sizeof(T));
    }
};

class ByteReader {
public:
    explicit ByteReader(const std::vector<uint8_t>& b) : bytes_(b) {}
    template <class T> T Get() {
        static_assert(std::is_trivially_copyable_v<T>);
        if (Remaining() < sizeof(T)) throw std::runtime_error("file is truncated");
        T v;
        std::memcpy(&v, bytes_.data() + at_, sizeof(T));
        at_ += sizeof(T);
        return v;
    }
    // Checks a declared element count against the bytes really present, before anything is allocated.
    void Require(uint64_t count, uint64_t size) const {
        if (count > Remaining() / size) throw std::runtime_error("file is truncated");
    }
    size_t Remaining() const { return bytes_.size() - at_; }

private:
    const std::vector<uint8_t>& bytes_;
    size_t at_ = 0;
};

inline std::vector<uint8_t> ReadFileBytes(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open file");
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) throw std::runtime_error("cannot read " + path);
    return b;
}

inline void WriteFileBytes(const std::string& path, const std::vector<uint8_t>& b) {
    std::ofstream out(path, std::ios::binary);
    if (!out) throw std::runtime_error("cannot write " + path);
    out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    out.close();
    if (!out) throw std::runtime_error("failed while writing " + path);
}

} // namespace bwgf
