// hello-stdcxx - Pinstant SDK sample for "cxx_stdlib": "libstdc++" (docs/cxx-stdlib.md):
//   the full C++17 standard library (containers, std::function, iostreams,
//   string streams, <regex>, <random>, fstream on the save folder).
//   Each check prints a line on screen and in the log. Esc exits.
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <regex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>
#include <pinstant/pin.h>

static std::vector<std::string> lines;

static void check(const std::string &what, bool ok)
{
    lines.push_back((ok ? "ok   " : "FAIL ") + what);
    pin_log("hello-stdcxx: %s %s", ok ? "ok" : "FAIL", what.c_str());
}

int pin_main(int, char **)
{
    std::unordered_map<std::string, std::function<int(int)>> ops;
    ops["double"] = [](int x) { return x * 2; };
    ops["square"] = [](int x) { return x * x; };
    check("unordered_map + std::function", ops["double"](21) == 42 && ops["square"](7) == 49);

    std::ostringstream os;
    os << "pi=" << std::fixed << std::setprecision(3) << 3.14159 << " n=" << 12345;
    check("ostringstream: " + os.str(), os.str() == "pi=3.142 n=12345");

    std::istringstream is("10 20 thirty");
    int a = 0, b = 0; std::string c;
    is >> a >> b >> c;
    check("istringstream", a == 10 && b == 20 && c == "thirty");

    std::regex re("([a-z]+)-([0-9]+)");
    std::smatch m;
    std::string s = "sprite-42";
    check("regex", std::regex_match(s, m, re) && m[2] == "42");

    std::mt19937 rng(1234);
    std::uniform_int_distribution<int> die(1, 6);
    int sum = 0;
    for (int i = 0; i < 100; i++) sum += die(rng);
    check("mt19937 + distribution", sum > 200 && sum < 500);

    std::map<std::string, std::variant<int, std::string>> vars{{"x", 3}, {"name", std::string("cat")}};
    check("map + variant", std::get<int>(vars["x"]) == 3 && std::get<std::string>(vars["name"]) == "cat");

    auto up = std::make_unique<std::vector<double>>(std::initializer_list<double>{3.5, 1.25, 2.0});
    std::sort(up->begin(), up->end());
    check("unique_ptr + sort", (*up)[0] == 1.25);

    check("to_string / stod", std::to_string(17) == "17" && std::stod("2.5") == 2.5);

    {
        std::ofstream out("save:hello-stdcxx.txt");
        out << "line one\n" << 99 << "\n";
    }
    std::ifstream in("save:hello-stdcxx.txt");
    std::string first; int num = 0;
    std::getline(in, first);
    in >> num;
    check("ofstream / ifstream", first == "line one" && num == 99);

    std::cout << "hello-stdcxx: std::cout works" << std::endl;

    pin_fb fb;
    if (pin_fb_init(&fb, 640, 360) < 0) pin_panic("hello-stdcxx: no framebuffer");
    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_key_pressed(PIN_KEY_ESCAPE)) break;
        pin_fb_clear(&fb, PIN_RGB(16, 24, 40));
        pin_fb_text(&fb, 12, 12, 2, PIN_RGB(255, 255, 255), "C++ standard library (libstdc++)");
        int y = 48;
        for (const std::string &l : lines) {
            pin_fb_text(&fb, 12, y, 1, l[0] == 'o' ? PIN_RGB(120, 255, 140) : PIN_RGB(255, 90, 90), l.c_str());
            y += 14;
        }
        pin_fb_present(&fb);
    }
    pin_fb_free(&fb);
    return 0;
}
