// C++26 test: the language (pack indexing, placeholder variables,
// "= delete" with a reason, constexpr placement new), std::format,
// ranges (zip, enumerate, concat, cartesian_product, fold, to),
// coroutines, exceptions and RTTI, flat_map, expected, mdspan,
// saturation arithmetic and function_ref. It uses no threads, files or
// locales, so it runs on each target that has libc++. Prints
// "cxx26: ALL PASSED" when all checks pass.
#include <algorithm>
#include <coroutine>
#include <cstdio>
#include <exception>
#include <expected>
#include <flat_map>
#include <format>
#include <functional>
#include <map>
#include <mdspan>
#include <memory>
#include <numeric>
#include <ranges>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

#if __cplusplus <= 202302L
#error "compile this test with -std=c++2c"
#endif

static int fails;
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                 \
      fails++;                                                                 \
    }                                                                          \
  } while (0)

// Language: pack indexing (P2662).
/// Return the first and the last argument of a pack, by index.
template <typename... Ts> constexpr auto first_last(Ts... xs) {
  return std::pair{xs...[0], xs...[sizeof...(Ts) - 1]};
}

// Language: "= delete" with a reason (P2573).
/// Accept an int; a double is refused at compile time with a message.
void only_int(int) {}
/// Refused: the reason is in the error message.
void only_int(double) = delete("use an int");

// Language: constexpr placement new (P2747).
/// Construct an int in storage at compile time and return its value.
constexpr int placement() {
  std::allocator<int> a;
  int *p = a.allocate(1);
  std::construct_at(p, 42);
  int *q = ::new (p) int(43);
  int v = *q;
  a.deallocate(p, 1);
  return v;
}
static_assert(placement() == 43);

// Coroutines: a small generator.
/// A lazy sequence of values that a coroutine gives with co_yield.
template <typename T> struct gen {
  /// The coroutine state: the last value, and an exception if one escaped.
  struct promise_type {
    T value{};
    std::exception_ptr error;
    /// Make the generator object for this coroutine.
    gen get_return_object() {
      return gen{std::coroutine_handle<promise_type>::from_promise(*this)};
    }
    /// Start suspended: the first value comes at the first next().
    std::suspend_always initial_suspend() noexcept { return {}; }
    /// Stay suspended at the end, so that the caller sees done().
    std::suspend_always final_suspend() noexcept { return {}; }
    /// Keep the value and give control back to the caller.
    std::suspend_always yield_value(T v) {
      value = v;
      return {};
    }
    /// Nothing to do at co_return.
    void return_void() {}
    /// Keep the exception for the caller.
    void unhandled_exception() { error = std::current_exception(); }
  };
  std::coroutine_handle<promise_type> h;
  /// Take ownership of the coroutine handle.
  explicit gen(std::coroutine_handle<promise_type> h) : h(h) {}
  /// Take the coroutine handle of another generator.
  gen(gen &&o) noexcept : h(std::exchange(o.h, {})) {}
  /// Destroy the coroutine frame.
  ~gen() {
    if (h)
      h.destroy();
  }
  /// Resume the coroutine. Return false at the end; rethrow its exception.
  bool next() {
    h.resume();
    if (h.promise().error)
      std::rethrow_exception(h.promise().error);
    return !h.done();
  }
  /// The last value that the coroutine gave.
  T value() const { return h.promise().value; }
};

/// Give the Fibonacci numbers below limit.
static gen<long> fib(long limit) {
  long a = 0, b = 1;
  while (a < limit) {
    co_yield a;
    a = std::exchange(b, a + b);
  }
}

/// Give 1, 2, then throw.
static gen<int> failing() {
  co_yield 1;
  co_yield 2;
  throw std::runtime_error("coroutine failed");
}

// Exceptions and RTTI.
/// A base class with a virtual destructor, for dynamic_cast.
struct Base {
  /// Destroy the object through a pointer to the base class.
  virtual ~Base() = default;
};
/// A class derived from Base.
struct Derived : Base {};
static int destroyed;
/// Count its destruction, to check unwinding.
struct Guard {
  /// Count one more destroyed guard.
  ~Guard() { destroyed++; }
};
/// Throw a std::out_of_range from two frames down, with guards on the way.
[[gnu::noinline]] static void inner(int v) {
  Guard g;
  if (v > 0)
    throw std::out_of_range(std::format("value {} is too large", v));
}
/// Call inner with a guard of its own.
[[gnu::noinline]] static void outer(int v) {
  Guard g;
  inner(v);
}

/// Divide, or give an error string for a zero divisor.
static std::expected<int, std::string> divide(int a, int b) {
  if (b == 0)
    return std::unexpected("divide by zero");
  return a / b;
}

/// Sum two ints (for function_ref).
static int add(int a, int b) { return a + b; }

/// Run all of the checks and print the result.
int main() {
  // Language.
  auto [f, l] = first_last(1, 'x', 3.5, 7L);
  CHECK(f == 1 && l == 7L);
  auto [_, second] = std::pair{10, 20}; // placeholder variable (P2169)
  auto [_, third] = std::pair{30, 40};
  CHECK(second == 20 && third == 40);
  only_int(1);

  // std::format.
  CHECK(std::format("{:>6}|{:<4}|{:^5}", 42, "ab", 'c') == "    42|ab  |  c  ");
  CHECK(std::format("{:#x} {:08.3f} {:+}", 255, 3.14159, 7) ==
        "0xff 0003.142 +7");
  CHECK(std::format("{}", std::vector{1, 2, 3}) == "[1, 2, 3]");
  CHECK(std::format("{::02}", std::vector{1, 2}) == "[01, 02]");
  CHECK(std::format("{}", std::pair{1, "a"}) == "(1, \"a\")");
  CHECK(std::format("{:.2e}", 12345.678) == "1.23e+04");
#ifdef __cpp_lib_to_string
  CHECK(std::to_string(1.5) == "1.5"); // C++26: to_string uses format
#endif

  // Ranges.
  std::vector<int> a{1, 2, 3, 4, 5, 6};
  std::vector<std::string> names{"one", "two", "three"};
  auto evens = a | std::views::filter([](int x) { return x % 2 == 0; }) |
               std::views::transform([](int x) { return x * x; }) |
               std::ranges::to<std::vector>();
  CHECK((evens == std::vector{4, 16, 36}));
  std::string zipped;
  for (auto [n, s] : std::views::zip(a, names))
    zipped += std::format("{}={} ", n, s);
  CHECK(zipped == "1=one 2=two 3=three ");
  std::string en;
  for (auto [i, s] : std::views::enumerate(names))
    en += std::format("{}:{} ", i, s);
  CHECK(en == "0:one 1:two 2:three ");
  std::vector<int> b{7, 8};
  auto cat = std::views::concat(a, b) | std::ranges::to<std::vector>();
  CHECK(cat.size() == 8 && cat.back() == 8);
  CHECK(std::ranges::distance(std::views::cartesian_product(a, b)) == 12);
  CHECK(std::ranges::fold_left(a, 0, std::plus{}) == 21);
  auto runs = std::vector{1, 2, 2, 3, 1} |
              std::views::chunk_by([](int x, int y) { return x <= y; }) |
              std::ranges::to<std::vector<std::vector<int>>>();
  CHECK(runs.size() == 2 && runs[0].size() == 4);
  CHECK(std::ranges::contains(a, 4));

  // Coroutines.
  std::vector<long> fibs;
  for (auto g = fib(100); g.next();)
    fibs.push_back(g.value());
  CHECK((fibs == std::vector<long>{0, 1, 1, 2, 3, 5, 8, 13, 21, 34, 55, 89}));
  int got = 0;
  try {
    for (auto g = failing(); g.next();)
      got += g.value();
    CHECK(false);
  } catch (const std::runtime_error &e) {
    CHECK(std::string(e.what()) == "coroutine failed");
  }
  CHECK(got == 3);

  // Exceptions and RTTI.
  destroyed = 0;
  try {
    outer(5);
    CHECK(false);
  } catch (const std::logic_error &e) {
    CHECK(std::string(e.what()) == "value 5 is too large");
    CHECK(typeid(e) == typeid(std::out_of_range));
  }
  CHECK(destroyed == 2);
  try {
    throw 42;
  } catch (int v) {
    CHECK(v == 42);
  }
  std::unique_ptr<Base> p = std::make_unique<Derived>();
  CHECK(dynamic_cast<Derived *>(p.get()) != nullptr);
  try {
    (void)std::vector<int>().at(1);
    CHECK(false);
  } catch (const std::out_of_range &) {
  }
  try {
    std::string fmt = "{:d}";
    (void)std::vformat(fmt, std::make_format_args(fmt));
    CHECK(false);
  } catch (const std::format_error &) {
  }

  // Containers and utilities.
  std::flat_map<std::string, int> fm;
  fm["b"] = 2;
  fm["a"] = 1;
  fm["c"] = 3;
  CHECK(fm.begin()->first == "a" && fm.size() == 3);
  CHECK(divide(10, 2).value() == 5);
  CHECK(!divide(1, 0) && divide(1, 0).error() == "divide by zero");
  int grid[6] = {1, 2, 3, 4, 5, 6};
  std::mdspan m(grid, 2, 3);
  CHECK((m[1, 2] == 6 && m.extent(0) == 2));
  CHECK(std::saturating_add<signed char>(100, 100) == 127);
  CHECK(std::saturating_sub<unsigned>(1u, 2u) == 0u);
  std::function_ref<int(int, int)> fr = add;
  CHECK(fr(2, 3) == 5);
  auto bf = std::bind_front<add>(10);
  CHECK(bf(5) == 15);
  std::map<int, std::string> mp{{1, "x"}};
  CHECK(mp.contains(1));

  std::printf("cxx26: %s (%d failures)\n", fails ? "FAILED" : "ALL PASSED",
              fails);
  return fails != 0;
}
