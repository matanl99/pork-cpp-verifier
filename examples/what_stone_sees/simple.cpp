// Three functions with the same task: tell the log, and say whether the
// text starts with "ok". See docs/what_stone_sees.md.
#include <string>
#include <string_view>

class Log {
public:
    virtual ~Log() = default;
    virtual void write(std::string_view line) = 0;
};

// 1: the view is read after the call
bool after(std::string_view text, Log& log) {
    log.write("checking");
    return text.starts_with("ok");
}

// 2: the view is read before the call
bool before(std::string_view text, Log& log) {
    const bool good = text.starts_with("ok");
    log.write("checked");
    return good;
}

// 3: a copy of one's own is read after the call
bool own_copy(std::string_view text, Log& log) {
    const std::string mine(text);
    log.write("checking");
    return mine.starts_with("ok");
}

// 4: the parameter owns the text
bool owning(std::string text, Log& log) {
    log.write("checking");
    return text.starts_with("ok");
}

// 5: the core decides, and a shell that it does not see does the logging
struct Decision {
    bool good;
    bool log_it;
};
Decision decide(std::string_view text) { return Decision{text.starts_with("ok"), true}; }
