// SPDX-License-Identifier: BSD-3-Clause
//
// Host stand-in for pgo-browser-profile.patch. test_profiles.py cuts
// DumpBrowserProfilingData() out of the patch, compiles it here with
// -fprofile-generate against small doubles of the base:: calls it makes, and
// runs it against the real profile runtime. This checks the patch's own lines
// and the runtime calls. It does not check that the patch compiles in Chromium.
//
// The doubles copy these declarations at the Chromium pin:
//   base::File flags and error_details()   base/files/file.h:63-68,206
//   base::FileToFILE()                     base/files/file_util_posix.cc:1479-1486
//   base::WriteClangProfilingProfile()     base/test/clang_profiling.cc:32-48
//
//   fixture DIR ITERATIONS DUMPS
// does ITERATIONS of work, then DUMPS times: dump into DIR, work again.

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <iostream>
#include <string>
#include <utility>

extern "C" int __llvm_profile_dump(void);
// Declared the way the patch and content/child/child_thread_impl.cc declare it.
extern "C" void __llvm_profile_set_file_object(FILE* File, int EnableMerge);

namespace base {

class FilePath {
 public:
  explicit FilePath(std::string value) : value_(std::move(value)) {}
  FilePath Append(const std::string& part) const {
    return FilePath(value_ + "/" + part);
  }
  const std::string& value() const { return value_; }

 private:
  std::string value_;
};

std::ostream& operator<<(std::ostream& out, const FilePath& path) {
  return out << path.value();
}

bool CreateDirectory(const FilePath& path) {
  return mkdir(path.value().c_str(), 0700) == 0 || access(path.value().c_str(), W_OK) == 0;
}

class File {
 public:
  enum Flags : uint32_t {
    FLAG_OPEN_ALWAYS = 1 << 2,
    FLAG_READ = 1 << 5,
    FLAG_WRITE = 1 << 6,
  };
  File(const FilePath& path, uint32_t flags) {
    if (flags == (FLAG_OPEN_ALWAYS | FLAG_READ | FLAG_WRITE)) {
      fd_ = open(path.value().c_str(), O_RDWR | O_CREAT, 0600);
    }
  }
  File(File&& other) : fd_(other.TakePlatformFile()) {}
  ~File() {
    if (fd_ >= 0) {
      close(fd_);
    }
  }
  bool IsValid() const { return fd_ >= 0; }
  int error_details() const { return -1; }
  int GetPlatformFile() const { return fd_; }
  int TakePlatformFile() { return std::exchange(fd_, -1); }

 private:
  int fd_ = -1;
};

FILE* FileToFILE(File file, const char* mode) {
  int unowned = file.GetPlatformFile();
  FILE* stream = fdopen(file.TakePlatformFile(), mode);
  if (!stream) {
    close(unowned);
  }
  return stream;
}

void WriteClangProfilingProfile() {
  __llvm_profile_dump();
}

}  // namespace base

#define ERROR 0
#define LOG(severity) std::cerr

namespace {
#include PATCHED_FUNCTION
}  // namespace

__attribute__((noinline)) long Work(long iterations) {
  long sum = 0;
  for (long i = 0; i < iterations; ++i) {
    sum += (i % 3) ? i : -1;
  }
  return sum;
}

int main(int argc, char** argv) {
  if (argc != 4) {
    return 2;
  }
  long iterations = atol(argv[2]);
  long result = Work(iterations);
  for (int i = 0; i < atoi(argv[3]); ++i) {
    DumpBrowserProfilingData(base::FilePath(argv[1]));
    result += Work(iterations);
  }
  // Leave without exit handlers, as an Android process does when it is killed.
  fflush(nullptr);
  _exit(result == 0 ? 1 : 0);
}
