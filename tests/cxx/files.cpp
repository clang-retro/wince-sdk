// Checks std::filesystem, the file streams and the clocks.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
namespace fs = std::filesystem;
static int failures;
/// Records a failed check.
static void check(bool ok, const char *what) {
  if (!ok) {
    ++failures;
    std::printf("FAIL: %s\n", what);
  }
}
/// Runs the checks and prints a summary.
int main() {
  std::error_code ec;
  fs::path dir = "fstest";
  fs::remove_all(dir, ec);
  check(fs::create_directory(dir), "create_directory");
  {
    std::ofstream o(dir / "a.txt", std::ios::binary);
    o << "hello " << 42 << "\n";
  }
  {
    std::ifstream i(dir / "a.txt");
    std::string w;
    int n = 0;
    i >> w >> n;
    check(w == "hello" && n == 42, "ifstream");
  }
  check(fs::exists(dir / "a.txt"), "exists");
  check(fs::file_size(dir / "a.txt") == 9, "file_size");
  fs::rename(dir / "a.txt", dir / "b.txt");
  int count = 0;
  for (auto &e : fs::directory_iterator(dir)) {
    ++count;
    check(e.path().filename() == "b.txt", "dir entry");
  }
  check(count == 1, "directory_iterator");
  // The current directory: relative names start there.
  fs::path old_cwd = fs::current_path();
  fs::current_path(dir);
  check(fs::exists("b.txt"), "current_path");
  check(fs::absolute("b.txt").is_absolute(), "absolute");
  fs::copy_file("b.txt", "c.txt");
  check(fs::file_size("c.txt") == 9, "copy_file");
  fs::current_path(old_cwd);
  check(fs::current_path() == old_cwd, "current_path back");
  check(fs::remove_all(dir) == 3, "remove_all");
  check(!fs::exists(dir), "removed");
  auto t0 = std::chrono::steady_clock::now();
  check(std::chrono::system_clock::now().time_since_epoch().count() > 0,
        "system_clock");
  check(std::chrono::steady_clock::now() >= t0, "steady_clock");
  std::printf("files: %s (%d failures)\n", failures ? "FAILED" : "ALL PASSED",
              failures);
  return failures != 0;
}
