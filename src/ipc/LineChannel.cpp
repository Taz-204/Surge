#include "ipc/LineChannel.h"

#include <cstdio>

namespace vortex::ipc {

ReadResult StreamChannel::readLine(std::string& out) {
    out.clear();
    bool tooLong = false;
    bool any = false;

    for (;;) {
        const int c = in_.get();
        if (c == std::char_traits<char>::eof()) {
            if (!any) {
                return ReadResult::Closed;
            }
            break;  // final line without a newline
        }
        any = true;
        if (c == '\n') {
            break;
        }
        if (tooLong) {
            continue;
        }
        if (out.size() >= kMaxLineBytes) {
            tooLong = true;
            out.clear();
            continue;
        }
        out.push_back(static_cast<char>(c));
    }

    if (!out.empty() && out.back() == '\r') {
        out.pop_back();
    }
    return tooLong ? ReadResult::TooLong : ReadResult::Line;
}

bool StreamChannel::writeLine(const std::string& line) {
    out_ << line << '\n';
    out_.flush();
    return static_cast<bool>(out_);
}

}  // namespace vortex::ipc
