// SPDX-License-Identifier: GPL-3.0-or-later
#include "vm/crosvm_command.h"
#include <iostream>
#include <stdexcept>
#include <string>

using namespace droidvm::vm;
namespace {
void require_eq(int64_t actual, int64_t expected, const char* label) {
    if (actual != expected) {
        throw std::runtime_error(std::string(label) + ": expected " + std::to_string(expected) +
            ", got " + std::to_string(actual));
    }
}

Json::Value make_vm(const char* backend, bool gpu, bool simplefb, const char* protected_vm) {
    Json::Value item(Json::objectValue);
    item["backend"] = backend;
    item["protected_vm"] = protected_vm;
    item["gpu_backend"] = "GPU_VIRGLRENDERER";
    item["gpu_mode"] = "NATIVE";
    item["gpu_guest_pool_mb"] = 1024;
    item["gpu_guest_prealloc_mb"] = 512;
    Json::Value screens(Json::objectValue);
    screens["gpu-0"]["enabled"] = gpu;
    screens["simplefb"]["enabled"] = simplefb;
    item["screens"] = screens;
    return item;
}
}

int main() {
    try {
        // crosvm + GPU + no simplefb -> allocates 64 MiB PCI BAR4 boot framebuffer.
        require_eq(boot_guest_prealloc_mb(make_vm("crosvm", true, false, "pseudo_unprotected")),
            64, "crosvm gpu pseudo_unprotected");

        // simplefb active -> crosvm carves SharedFramebuffer from --mem, no BAR4 headroom.
        require_eq(boot_guest_prealloc_mb(make_vm("crosvm", true, true, "pseudo_unprotected")),
            0, "crosvm gpu + simplefb");
        require_eq(boot_guest_prealloc_mb(make_vm("crosvm", false, true, "pseudo_unprotected")),
            0, "crosvm simplefb only");

        // Headless crosvm VM (no GPU) -> no BAR4 headroom.
        require_eq(boot_guest_prealloc_mb(make_vm("crosvm", false, false, "pseudo_unprotected")),
            0, "crosvm headless");

        // QEMU backend on Gunyah -> never allocates crosvm BAR4.
        require_eq(boot_guest_prealloc_mb(make_vm("qemu", true, false, "pseudo_unprotected")),
            0, "qemu with gpu");

        // Protected VM with GPU prealloc + VPU guest pool + BAR4 headroom.
        auto pvm = make_vm("crosvm", true, false, "protected_without_firmware");
        pvm["vpu_enabled"] = true;
        pvm["vpu_guest_pool_mb"] = 192;
        require_eq(boot_guest_prealloc_mb(pvm), 64 + 512 + 192, "crosvm pvm gpu + vpu + bar4");

        // Headless protected VM with VPU still counts media_guest without BAR4 headroom.
        auto headless_vpu = make_vm("crosvm", false, false, "protected_without_firmware");
        headless_vpu["vpu_enabled"] = true;
        headless_vpu["vpu_guest_pool_mb"] = 192;
        require_eq(boot_guest_prealloc_mb(headless_vpu), 192, "crosvm headless pvm vpu");

        std::cout << "Boot prealloc contract checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
