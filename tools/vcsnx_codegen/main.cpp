// vcsnx_codegen: the VCS translated code from the player's own EBOOT (2026-10-15, fps stage 3).
//   vcsnx_codegen <EBOOT> --classic|--fast|--locals <output dir> [--no-patches] [--line-map] [--namespace <name>]
#include "auto_generate.hpp"

#include <algorithm>
#include <cctype>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>

namespace {

int usage() {
    std::cerr << "usage: vcsnx_codegen <EBOOT> --classic|--fast|--locals <output dir> [--no-patches] [--line-map] [--namespace <name>]\n";
    return 2;
}

}  // namespace

int main(int argc, char **argv) {
    try {
        if (argc < 4) return usage();
        vcsnx::codegen::Options options;
        const std::string_view mode = argv[2];
        if (mode == "--classic") options.mode = vcsnx::codegen::Mode::Classic;
        else if (mode == "--fast") options.mode = vcsnx::codegen::Mode::Fast;
        else if (mode == "--locals") options.mode = vcsnx::codegen::Mode::Locals;
        else return usage();
        for (int i = 4; i < argc; ++i) {
            const std::string_view flag = argv[i];
            if (flag == "--no-patches") options.patches = false;
            else if (flag == "--line-map") options.line_map = true;
            else if (flag == "--namespace" && i + 1 < argc) {
                const std::string_view name = argv[++i];
                const bool identifier = !name.empty() && std::isdigit(static_cast<unsigned char>(name.front())) == 0 &&
                                        std::all_of(name.begin(), name.end(), [](char c) {
                                            return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
                                        });
                if (!identifier) return usage();
                options.inner_namespace = std::string(name);
            }
            else return usage();
        }
        return vcsnx::codegen::generate_auto(argv[1], argv[3], options);
    } catch (const std::exception &error) {
        std::cerr << "vcsnx_codegen error: " << error.what() << "\n";
        return 1;
    }
}
