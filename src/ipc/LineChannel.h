#pragma once

#include <cstddef>
#include <istream>
#include <ostream>
#include <string>

namespace vortex::ipc {

inline constexpr size_t kMaxLineBytes = 1024 * 1024;   // one request or response line
inline constexpr size_t kMaxSourceBytes = 512 * 1024;  // one script source

enum class ReadResult {
    Line,     // a complete line (terminator removed)
    TooLong,  // the line exceeded kMaxLineBytes and was discarded through its newline
    Closed,   // the peer went away
};

// Transport-independent line I/O. The protocol is newline-delimited JSON on top of this.
class LineChannel {
public:
    virtual ~LineChannel() = default;
    virtual ReadResult readLine(std::string& out) = 0;
    virtual bool writeLine(const std::string& line) = 0;
};

// Adapter over std::istream / std::ostream. Used for --serve-stdio and for tests.
class StreamChannel : public LineChannel {
public:
    StreamChannel(std::istream& in, std::ostream& out) : in_(in), out_(out) {}
    ReadResult readLine(std::string& out) override;
    bool writeLine(const std::string& line) override;

private:
    std::istream& in_;
    std::ostream& out_;
};

}  // namespace vortex::ipc
