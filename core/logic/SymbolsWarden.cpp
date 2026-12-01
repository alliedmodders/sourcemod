#include "SymbolsWarden.h"
#include "am-platform.h"
#include "am-string.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <filesystem>
#include <unordered_set>
#if defined( KE_LINUX )
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <spawn.h>
#include <fcntl.h>
#include <elf.h>
#endif

#if defined( KE_LINUX )
// This function resolves a library like LD would have if you had dlopen() (with a few catch)
std::string resolve_library(const std::string& name) {
    std::filesystem::path exe_path = std::filesystem::canonical("/proc/self/exe");
    if (exe_path.empty()) {
        return {};
    }

#if defined ( KE_ARCH_X64 )
    constexpr const char* loader = "/lib64/ld-linux-x86-64.so.2";
#else
    constexpr const char* loader = "/lib/ld-linux.so.2";
#endif

    int fd[2];
    if (pipe2(fd, O_CLOEXEC) == -1) {
        return {};
    }

    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0) {
        close(fd[0]);
        close(fd[1]);
        return {};
    }

    // Enqueue actions unless there's an error
    int err = posix_spawn_file_actions_addclose(&actions, fd[0]);
    if (err == 0) {
        err = posix_spawn_file_actions_adddup2(
            &actions, fd[1], STDOUT_FILENO);
    }

    if (err == 0 && fd[1] != STDOUT_FILENO) {
        err = posix_spawn_file_actions_addclose(&actions, fd[1]);
    }

    char* const argv[] = {
        const_cast<char*>(loader),
        const_cast<char*>("--list"),
        const_cast<char*>("--preload"),
        const_cast<char*>(name.c_str()),
        const_cast<char*>(exe_path.c_str()),
        nullptr
    };

    pid_t pid;
    if (err == 0) {
        err = posix_spawn(
            &pid, loader, &actions, nullptr, argv, environ);
    }

    posix_spawn_file_actions_destroy(&actions);
    close(fd[1]);

    // If we have error'd at any point above, bail out
    if (err) {
        close(fd[0]);
        return {};
    }

    std::string output;
    char buffer[4096];
    ssize_t n;

    for (;;) {
        n = read(fd[0], buffer, sizeof(buffer));

        if (n > 0)
            output.append(buffer, n);
        else if (n == -1 && errno == EINTR)
            continue;
        else
            break;
    }

    close(fd[0]);

    int status;
    pid_t result;

    do {
        result = waitpid(pid, &status, 0);
    } while (result == -1 && errno == EINTR);

    if (n < 0 || result == -1 ||
        !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return {};
    }

    // Extract the resolved filename from ld-linux's output.
    const std::string prefix = name + " => ";

    auto begin = output.find(prefix);
    if (begin == std::string::npos) {
        return {};
    }

    begin += prefix.size();
    auto end = output.find(" (", begin);
    if (end == std::string::npos) {
        return {};
    }

    return output.substr(begin, end - begin);
}

bool parse_dynsym(const std::string& filepath, std::unordered_set<std::string>& protected_symbols, bool include_weak) {
    int fd = open(filepath.c_str(), O_RDONLY);
    if (fd < 0) {
        return false;
    }

    struct stat st;
    if (fstat(fd, &st) < 0) {
        close(fd);
        return false;
    }

    void* map = mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) {
        return false;
    }

#if defined( KE_ARCH_X64 )
    using Elf_Shdr = Elf64_Shdr;
    using Elf_Ehdr = Elf64_Ehdr;
    using Elf_Sym = Elf64_Sym;
#define ELF_ST_TYPE ELF64_ST_TYPE
#define ELF_ST_BIND ELF64_ST_BIND
#define ELF_ST_VISIBILITY ELF64_ST_VISIBILITY
#else
    using Elf_Shdr = Elf32_Shdr;
    using Elf_Ehdr = Elf32_Ehdr;
    using Elf_Sym = Elf32_Sym;
#define ELF_ST_TYPE ELF32_ST_TYPE
#define ELF_ST_BIND ELF32_ST_BIND
#define ELF_ST_VISIBILITY ELF32_ST_VISIBILITY
#endif
    auto* ehdr = static_cast<Elf_Ehdr*>(map);

    if (std::memcmp(ehdr->e_ident, ELFMAG, SELFMAG) != 0) {
        munmap(map, st.st_size);
        return false;
    }

    // 2. Locate Section Headers and Section Header String Table (.shstrtab)
    auto base = static_cast<const std::int8_t*>(map);
    auto shdr = reinterpret_cast<const Elf_Shdr*>(base + ehdr->e_shoff);

    // Locate .dynsym and .dynstr
    int dynsym = -1;
    int dynstr = -1;
    for (int i = 0; i < ehdr->e_shnum && (dynsym == -1 || dynstr == -1); ++i) {
        if (shdr[i].sh_type == SHT_DYNSYM) {
            dynsym = i;
        } else if (shdr[i].sh_type == SHT_STRTAB) {
            dynstr = i;
        }
    }

    if (dynsym == -1 || dynstr == -1) {
        munmap(map, st.st_size);
        return false;
    }

    // Iterate through .dynsym
    const auto& dynsym_hdr = shdr[dynsym];
    const auto& dynstr_hdr = shdr[dynstr];

    const char* str = reinterpret_cast<const char*>(base + dynstr_hdr.sh_offset);

    auto syms = reinterpret_cast<const Elf_Sym*>(base + dynsym_hdr.sh_offset);
    size_t sym_count = dynsym_hdr.sh_size / sizeof(Elf_Sym);

    for (size_t j = 0; j < sym_count; ++j) {
        const auto& sym = syms[j];

        // Filter out undefined (imported) symbols
        if (sym.st_shndx != SHN_UNDEF) {
            // We only want public global (and maybe weak) symbols
            unsigned char bind = ELF_ST_BIND(sym.st_info);
            unsigned char visi = ELF_ST_VISIBILITY(sym.st_other);

            if ((visi == STV_PROTECTED || visi == STV_DEFAULT)
            && ((include_weak && bind == STB_WEAK) || bind == STB_GLOBAL)) {
                const char* sym_name = str + sym.st_name;
                protected_symbols.emplace(sym_name);
            }
        }
    }

    munmap(map, st.st_size);
    return true;
}

static std::unordered_set<std::string> g_protected_libstdcpp;

bool initialize_linux(char* error, size_t maxlength) {
    // Locate libstdc++
    auto libstdcpp = resolve_library("libstdc++.so.6");
    if (libstdcpp.empty()) {
        ke::SafeStrcpy(error, maxlength, "could not find libstdc++.so.6 for symbols protection");
        return false;
    }

    // Now that we have located libstdc++, parse its .dynsym section
    // and store all the symbols we want to protect
    if (!parse_dynsym(libstdcpp, g_protected_libstdcpp, true)) {
        ke::SafeStrcpy(error, maxlength, "could not parse libstdc++.so.6 for symbols protection");
        return false;
    }

    return true;
}
#endif

static SymbolsWarden g_Warden;
SourceMod::ISymbolsWarden* g_SymWarden = &g_Warden;

bool SymbolsWarden::Initialize(char* error, size_t maxlength) {
#if defined( KE_LINUX )
    return initialize_linux(error, maxlength);
#else
    // Windows doesn't need protection :3
    return true;
#endif
}

std::pair<bool, std::string> SymbolsWarden::IsModulePolluting(const std::string& filepath) {
#if defined( KE_LINUX )
    std::unordered_set<std::string> dynsym;
    // Load the .dynsym of this module
    if (!parse_dynsym(filepath, dynsym, false)) {
        // If we can't parse somehow, assume the worst
        return { true, {} };
    }

    // Now check for collisions with libstdc++
    // Any collision == this module will pollute the global space
    for (const auto& sym : dynsym) {
        if (g_protected_libstdcpp.find(sym) != g_protected_libstdcpp.end()) {
            // Symbol pollution, kill them
            // And report the symbol that killed them
            return { true, sym };
        }
    }
#endif
    return { false, {} };
}