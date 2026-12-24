#ifndef EV3_FASTIO_HPP
#define EV3_FASTIO_HPP

#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#include <charconv>
#include <string_view>
#include <system_error>
#include <cstdint>
#include <cstring>

namespace ev3::fastio {

// errno of the last read or write in this thread, 0 after success
inline thread_local int last_error = 0;

// Lightweight file descriptor wrapper with pread/pwrite at offset 0
class FileDescriptor {
public:
    constexpr FileDescriptor() noexcept : fd_(-1) {}
    explicit FileDescriptor(int fd) noexcept : fd_(fd) {}
    
    FileDescriptor(const char* path, int flags) noexcept : fd_(-1) {
        open(path, flags);
    }

    ~FileDescriptor() {
        close();
    }

    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;

    FileDescriptor(FileDescriptor&& other) noexcept : fd_(other.fd_) {
        other.fd_ = -1;
    }

    FileDescriptor& operator=(FileDescriptor&& other) noexcept {
        if (this != &other) {
            close();
            fd_ = other.fd_;
            other.fd_ = -1;
        }
        return *this;
    }

    bool open(const char* path, int flags) noexcept {
        close();
        fd_ = ::open(path, flags | O_CLOEXEC);
        return fd_ >= 0;
    }

    void close() noexcept {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    bool is_open() const noexcept { return fd_ >= 0; }

    // True while the sysfs device behind this attribute still exists. An open
    // descriptor outlives the device; the kernel then fails reads with ENODEV.
    bool is_alive() const noexcept {
        if (fd_ < 0) return false;
        char c;
        return ::pread(fd_, &c, 1, 0) >= 0 || errno != ENODEV;
    }
    int get() const noexcept { return fd_; }

    // Fast zero-allocation read of integer using std::from_chars
    template <typename T>
    bool read_int(T& value) const noexcept {
        if (fd_ < 0) return done(false, EOPNOTSUPP);
        char buf[32];
        ssize_t n = ::pread(fd_, buf, sizeof(buf) - 1, 0);
        if (n <= 0) return done(false, n < 0 ? errno : ENODATA);
        buf[n] = '\0';
        
        // Skip leading whitespace
        const char* ptr = buf;
        while (*ptr == ' ' || *ptr == '\t' || *ptr == '\n' || *ptr == '\r') ptr++;
        
        const char* end = buf + n;
        auto [p, ec] = std::from_chars(ptr, end, value);
        return done(ec == std::errc(), EINVAL);
    }

    // Fast zero-allocation write of integer using std::to_chars
    template <typename T>
    bool write_int(T value) const noexcept {
        if (fd_ < 0) return done(false, EOPNOTSUPP);
        char buf[32];
        auto [p, ec] = std::to_chars(buf, buf + sizeof(buf) - 2, value);
        if (ec != std::errc()) return done(false, EINVAL);
        *p++ = '\n';
        size_t len = p - buf;
        return write_all(buf, len);
    }

    // Fast string read into buffer
    ssize_t read_str(char* out_buf, size_t max_len) const noexcept {
        if (!out_buf || max_len == 0) return -1;
        out_buf[0] = '\0';
        if (fd_ < 0) return done(false, EOPNOTSUPP), -1;
        ssize_t n = ::pread(fd_, out_buf, max_len - 1, 0);
        if (!done(n >= 0, errno)) return -1;
        // Trim trailing newline
        while (n > 0 && (out_buf[n - 1] == '\n' || out_buf[n - 1] == '\r' || out_buf[n - 1] == ' ')) {
            n--;
        }
        out_buf[n] = '\0';
        return n;
    }

    // Fast string write
    bool write_str(std::string_view str) const noexcept {
        if (fd_ < 0) return done(false, EOPNOTSUPP);
        char buf[64];
        // sysfs takes the whole value in one write; no name is longer
        if (str.size() + 1 > sizeof(buf)) return done(false, EINVAL);
        std::memcpy(buf, str.data(), str.size());
        buf[str.size()] = '\n';
        return write_all(buf, str.size() + 1);
    }

private:
    static bool done(bool ok, int error) noexcept {
        last_error = ok ? 0 : error;
        return ok;
    }
    bool write_all(const char* data, size_t len) const noexcept {
        const ssize_t n = ::pwrite(fd_, data, len, 0);
        return done(n == static_cast<ssize_t>(len), n < 0 ? errno : EIO);
    }

    int fd_;
};

} // namespace ev3::fastio

#endif // EV3_FASTIO_HPP
