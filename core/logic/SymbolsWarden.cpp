#include "SymbolsWarden.h"
#include "am-platform.h"
#include "am-string.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <filesystem>
#include <unordered_set>
#if defined( KE_LINUX )
#include <dlfcn.h>
#include <link.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <spawn.h>
#include <fcntl.h>
#include <elf.h>
#endif
#include <am-raii.h>

#if defined( KE_LINUX )
// This function resolves a library like LD would have if you had dlopen() (with a few catch)
std::string resolve_library(const std::string& name) {
    auto module = dlopen(name.c_str(), RTLD_NOLOAD);
    if (module) {
        auto close_module = ke::MakeScopeGuard([module]() { dlclose(module); });

        struct link_map* map = nullptr;
        if (dlinfo(module, RTLD_DI_LINKMAP, &map) == 0 && map != nullptr) {
            return map->l_name;
        }
    }
    
    std::error_code ec = {};
    std::filesystem::path exe_path = std::filesystem::canonical("/proc/self/exe", ec);
    if (ec || exe_path.empty()) {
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

bool parse_dynsym(const std::string& filepath,
    std::unordered_set<std::string>& protected_symbols,
    bool include_weak,
    std::string& gnu_unique_sym,
    bool& no_delete) {
    no_delete = false;
    gnu_unique_sym = "";

    int fd = open(filepath.c_str(), O_RDONLY);
    if (fd < 0) {
        return false;
    }
    auto close_fd = ke::MakeScopeGuard([fd]() { close(fd); });

    struct stat st;
    if (fstat(fd, &st) < 0) {
        return false;
    }

    void* map = mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (map == MAP_FAILED) {
        return false;
    }
    auto close_map = ke::MakeScopeGuard([map, st]() { munmap(map, st.st_size); });

#if defined( KE_ARCH_X64 )
    using Elf_Shdr = Elf64_Shdr;
    using Elf_Ehdr = Elf64_Ehdr;
    using Elf_Sym = Elf64_Sym;
    using Elf_Phdr = Elf64_Phdr;
    using Elf_Dyn = Elf64_Dyn;
#define ELF_ST_BIND ELF64_ST_BIND
#define ELF_ST_VISIBILITY ELF64_ST_VISIBILITY
#else
    using Elf_Shdr = Elf32_Shdr;
    using Elf_Ehdr = Elf32_Ehdr;
    using Elf_Sym = Elf32_Sym;
    using Elf_Phdr = Elf32_Phdr;
    using Elf_Dyn = Elf32_Dyn;
#define ELF_ST_BIND ELF32_ST_BIND
#define ELF_ST_VISIBILITY ELF32_ST_VISIBILITY
#endif
    const auto base = static_cast<const std::int8_t*>(map);
    const auto end = static_cast<const std::int8_t*>(base + st.st_size);
    auto is_within_map = [base, end](const void* ptr, const size_t size) -> bool {
        return ((reinterpret_cast<const std::int8_t*>(ptr) >= base
        && reinterpret_cast<const std::int8_t*>(ptr) < end)
        && ((reinterpret_cast<const std::int8_t*>(ptr) + size) >= base
        && (reinterpret_cast<const std::int8_t*>(ptr) + size) <= end
        && (reinterpret_cast<const std::int8_t*>(ptr) + size) >= ptr
        ));
    };

    if (!is_within_map(base, sizeof(Elf_Ehdr))) {
        return false;
    }

    const auto ehdr = reinterpret_cast<const Elf_Ehdr*>(base);
    if (std::memcmp(ehdr->e_ident, ELFMAG, SELFMAG) != 0) {
        return false;
    }

    if (!is_within_map(base, ehdr->e_shoff)) {
        return false;
    }
    auto shdr = reinterpret_cast<const Elf_Shdr*>(base + ehdr->e_shoff);

    if (!is_within_map(shdr, ehdr->e_shnum * sizeof(const Elf_Shdr))) {
        return false;
    }

    // Locate .dynsym and .dynstr
    unsigned int dynsym = 0xffff;
    unsigned int dynstr = 0xffff;
    for (int i = 0; i < ehdr->e_shnum && (dynsym == 0xffff || dynstr == 0xffff); ++i) {
        if (shdr[i].sh_type == SHT_DYNSYM) {
            dynsym = i;
            dynstr = shdr[i].sh_link;
        }
    }

    if (dynsym == 0xffff || dynstr == 0xffff) {
        return false;
    }

    if (dynsym >= ehdr->e_shnum || dynstr >= ehdr->e_shnum) {
        return false;
    }

    // Iterate through .dynsym
    const auto& dynsym_hdr = shdr[dynsym];
    const auto& dynstr_hdr = shdr[dynstr];

    if (!is_within_map(base, dynstr_hdr.sh_offset)) {
        return false;
    }
    const char* str = reinterpret_cast<const char*>(base + dynstr_hdr.sh_offset);

    if (!is_within_map(str, dynstr_hdr.sh_size)) {
        return false;
    }
    const char* str_end = str + dynstr_hdr.sh_size;

    if (!is_within_map(base, dynsym_hdr.sh_offset)) {
        return false;
    }
    auto syms = reinterpret_cast<const Elf_Sym*>(base + dynsym_hdr.sh_offset);

    size_t sym_count = dynsym_hdr.sh_size / sizeof(Elf_Sym);
    if (!is_within_map(syms, sym_count * sizeof(Elf_Sym))) {
        return false;
    }

    for (size_t j = 0; j < sym_count; ++j) {
        const auto& sym = syms[j];

        // Filter out undefined (imported) symbols
        if (sym.st_shndx != SHN_UNDEF) {
            // We only want public global (and maybe weak) symbols
            unsigned char bind = ELF_ST_BIND(sym.st_info);
            unsigned char visi = ELF_ST_VISIBILITY(sym.st_other);
            if (sym.st_name >= dynstr_hdr.sh_size) {
                return false;
            }

            if (!is_within_map(str, sym.st_name)) {
                return false;
            }
            const char* sym_name = str + sym.st_name;

            if (sym_name >= str_end) {
                return false;
            }

            if (std::memchr(sym_name, 0x0, static_cast<size_t>(str_end - sym_name)) == nullptr) {
                return false;
            }

            if ((visi == STV_PROTECTED || visi == STV_DEFAULT)
            && ((include_weak && bind == STB_WEAK) || bind == STB_GLOBAL)) {
                protected_symbols.emplace(sym_name);
            }

            if (bind == STB_GNU_UNIQUE
                && gnu_unique_sym.empty()
                && dlsym(RTLD_DEFAULT, sym_name) == nullptr) {
                gnu_unique_sym = sym_name;
            }
        }
    }

    // Look for NODELETE flag
    if (!is_within_map(base, ehdr->e_phoff)) {
        return false;
    }
    auto phdrs = reinterpret_cast<const Elf_Phdr*>(base + ehdr->e_phoff);

    if (!is_within_map(phdrs, ehdr->e_phnum * sizeof(const Elf_Phdr))) {
        return false;
    }

    for (int i = 0; i < ehdr->e_phnum && !no_delete; i++) {
        if (phdrs[i].p_type == PT_DYNAMIC) {
            if (!is_within_map(base, phdrs[i].p_offset)) {
                return false;
            }
            auto dyn = (Elf_Dyn *)(base + phdrs[i].p_offset);
            size_t dyn_count = phdrs[i].p_filesz / sizeof(Elf_Dyn);

            if (!is_within_map(dyn, dyn_count * sizeof(Elf_Dyn))) {
                return false;
            }
            auto dyn_end = dyn + dyn_count;

            for (; dyn < dyn_end && dyn->d_tag != DT_NULL && !no_delete; dyn++) {
                if (dyn->d_tag == DT_FLAGS_1) {
                    if (dyn->d_un.d_val & DF_1_NODELETE) {
                        no_delete = true;
                    }
                }
            }
        }
    }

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
    std::string gnu_unique;
    bool no_delete = false;
    if (!parse_dynsym(libstdcpp, g_protected_libstdcpp, true, gnu_unique, no_delete)) {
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

bool SymbolsWarden::IsModulePolluting(const std::string& filepath, char* error, size_t maxlength) const  {
#if defined( KE_LINUX )
    std::unordered_set<std::string> dynsym;
    // Load the .dynsym of this module
    // Look for STB_GNU_UNIQUE symbols
    // Look for NODELETE flag
    std::string gnu_unique;
    bool no_delete = false;

    if (!parse_dynsym(filepath, dynsym, false, gnu_unique, no_delete)) {
        // If we can't parse somehow, assume the worst
        ke::SafeStrcpy(error, maxlength, "could not parse module symbols");
        return true;
    }

    // Now check for collisions with libstdc++
    // Any collision == this module will pollute the global space
    for (const auto& sym : dynsym) {
        if (g_protected_libstdcpp.find(sym) != g_protected_libstdcpp.end()) {
            // Symbol pollution, kill them
            // And report the symbol that killed them
            ke::SafeSprintf(error, maxlength, "module will pollute \"%s\". Hide libstdc++ or the symbol you have defined", sym.c_str());
            return true;
        }
    }

    if (!gnu_unique.empty()) {
        ke::SafeSprintf(error, maxlength, "module contains a STB_GNU_UNIQUE \"%s\" symbol. Hide or remove it", gnu_unique.c_str());
        return true;
    }

    if (no_delete) {
        ke::SafeStrcpy(error, maxlength, "module contains NODELETE flag");
        return true;
    }
#endif
    return false;
}