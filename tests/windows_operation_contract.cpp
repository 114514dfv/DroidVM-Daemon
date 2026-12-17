// SPDX-License-Identifier: GPL-3.0-or-later
#include "pkg/windows_operation.h"
#include "services/tasks.h"
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace droidvm;

namespace {

std::string write_mock_wintool(const fs::path& dir) {
    const auto p = dir / "mock_wintool.sh";
    std::ofstream out(p);
    out << "#!/bin/sh\n"
        << "cmd=\"$1\"\n"
        << "if [ \"$cmd\" = \"inspect\" ]; then\n"
        << "  printf '{\"source\":\"iso\",\"member\":\"sources/install.wim\",\"compression\":\"LZX\",\"bytes\":4294967296,\"images\":[{\"index\":1,\"name\":\"Windows 11 Pro\",\"edition\":\"Professional\",\"arch\":\"arm64\",\"language\":\"en-US\",\"build\":\"26100\",\"expanded_bytes\":\"12000000000\"}]}\\n'\n"
        << "  exit 0\n"
        << "fi\n"
        << "if [ \"$cmd\" = \"uup\" ] && [ \"$2\" = \"updates\" ]; then\n"
        << "  printf '{\"items\":[{\"id\":\"9600076e-4052-45ba-9d6f-a475e5b22d74\",\"revision\":1,\"architecture\":\"arm64\",\"build\":\"26100.9457\",\"title\":\"2026-09 Security Update\"}],\"total\":1}\\n'\n"
        << "  exit 0\n"
        << "fi\n"
        << "if [ \"$cmd\" = \"plan\" ]; then\n"
        << "  printf '{\"index\":1,\"name\":\"Windows 11 Pro\",\"arch\":\"arm64\",\"format\":\"qcow2\",\"disk_mib\":40960,\"boot_requested\":true,\"partitions\":[{\"kind\":\"esp-fat32\",\"offset\":1048576,\"bytes\":272629760}]}\\n'\n"
        << "  exit 0\n"
        << "fi\n"
        << "if [ \"$cmd\" = \"build\" ]; then\n"
        << "  printf '{\"phase\":\"apply_windows\",\"done\":500,\"total\":1000}\\n'\n"
        << "  printf '{\"phase\":\"apply_windows\",\"done\":1000,\"total\":1000}\\n'\n"
        << "  printf '{\"phase\":\"complete\",\"result\":{\"ok\":true}}\\n'\n"
        << "  exit 0\n"
        << "fi\n"
        << "printf 'unknown mock command\\n' >&2\n"
        << "exit 2\n";
    out.close();
    chmod(p.c_str(), 0755);
    return p.string();
}

TaskView wait_done(TaskService& tasks, const CallContext& caller, const TaskRef& ref) {
    for (int i = 0; i < 200; ++i) {
        auto view = tasks.get(caller, ref);
        if (task_terminal(view.state)) return view;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    assert(false && "task timed out");
    return {};
}

} // namespace

int main() {
    const auto tmp = fs::temp_directory_path() / ("droidvm_winop_test_" + std::to_string(getpid()));
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    const auto mock = write_mock_wintool(tmp);

    pkg::WindowsOperationContext ctx;
    ctx.tool_path = mock;
    pkg::WindowsOperationService service(ctx);
    assert(service.available());

    TaskService tasks(TaskLimits{.workers = 2, .queued = 16, .records = 32, .background_workers = 1});
    const CallContext admin{"tester", true, true, true};

    // 1. inspect-source
    {
        Json::Value req(Json::objectValue);
        req["action"] = "inspect-source";
        req["sourcePath"] = "/tmp/win11.iso";
        const auto ref = tasks.submit(admin, {"windows_operation", "windows:inspect-source", 64u << 10, true, true},
            [&](TaskControl& ctl) { return service.execute(admin, req, ctl); });
        const auto view = wait_done(tasks, admin, ref);
        assert(view.state == TaskState::succeeded);
        assert(view.result["action"] == "inspect-source");
        assert(view.result["sourceInfo"]["images"].size() == 1);
        assert(view.result["sourceInfo"]["images"][0]["arch"] == "arm64");
        assert(view.result["sourceInfo"]["bytes"] == "4294967296");
    }

    // 2. uup-updates
    {
        Json::Value req(Json::objectValue);
        req["action"] = "uup-updates";
        req["architecture"] = "arm64";
        req["limit"] = 3;
        const auto ref = tasks.submit(admin, {"windows_operation", "windows:uup-updates", 64u << 10, true, true},
            [&](TaskControl& ctl) { return service.execute(admin, req, ctl); });
        const auto view = wait_done(tasks, admin, ref);
        assert(view.state == TaskState::succeeded);
        assert(view.result["uupCatalog"]["total"] == 1);
        assert(view.result["uupCatalog"]["items"][0]["build"] == "26100.9457");
    }

    // 3. build-disk with progress streaming
    {
        Json::Value req(Json::objectValue);
        req["action"] = "build-disk";
        req["sourcePath"] = "/tmp/win11.iso";
        req["index"] = 1;
        req["outputPath"] = (tmp / "win11.qcow2").string();
        req["sizeMib"] = 32768;
        req["format"] = "qcow2";
        const auto ref = tasks.submit(admin, {"windows_operation", "windows:build-disk", 64u << 10, true, true},
            [&](TaskControl& ctl) { return service.execute(admin, req, ctl); });
        const auto view = wait_done(tasks, admin, ref);
        assert(view.state == TaskState::succeeded);
        assert(view.progress.phase == "apply_windows");
        assert(view.progress.completed == 1000);
        assert(view.progress.total.has_value() && *view.progress.total == 1000);
        assert(view.result["outputPath"] == (tmp / "win11.qcow2").string());
    }

    // 4. Missing tool returns unavailable cleanly
    {
        pkg::WindowsOperationContext missing_ctx;
        missing_ctx.tool_path = (tmp / "nonexistent_wintool").string();
        pkg::WindowsOperationService missing_svc(missing_ctx);
        assert(!missing_svc.available());
        Json::Value req(Json::objectValue);
        req["action"] = "uup-updates";
        req["architecture"] = "arm64";
        const auto ref = tasks.submit(admin, {"windows_operation", "windows:uup-updates", 64u << 10, true, true},
            [&](TaskControl& ctl) { return missing_svc.execute(admin, req, ctl); });
        const auto view = wait_done(tasks, admin, ref);
        assert(view.state == TaskState::failed);
        assert(view.error == ErrorCode::unavailable);
    }

    // 5. data_dir discovery prefers usr/bin/wintool
    {
        const auto data_dir = tmp / "fake_data";
        fs::create_directories(data_dir / "usr/bin");
        fs::copy_file(mock, data_dir / "usr/bin/wintool");
        chmod((data_dir / "usr/bin/wintool").c_str(), 0755);
        pkg::WindowsOperationContext dir_ctx;
        dir_ctx.data_dir = data_dir.string();
        pkg::WindowsOperationService dir_svc(dir_ctx);
        assert(dir_svc.available());
        assert(dir_svc.resolved_tool() == (data_dir / "usr/bin/wintool").string());
    }

    // 5b. plan-disk + validator checks for new operations
    {
        Json::Value req(Json::objectValue);
        req["action"] = "plan-disk";
        req["sourcePath"] = "/tmp/win11.iso";
        req["index"] = 1;
        req["sizeMib"] = 40960;
        req["format"] = "qcow2";
        req["sectorSize"] = 4096;
        req["dataOnly"] = true;
        const auto norm = pkg::validate_windows_operation(req);
        assert(norm["sectorSize"].asUInt() == 4096);
        assert(norm["dataOnly"].asBool());
        const auto ref = tasks.submit(admin, {"windows_operation", "windows:plan-disk", 64u << 10, true, true},
            [&](TaskControl& ctl) { return service.execute(admin, norm, ctl); });
        const auto view = wait_done(tasks, admin, ref);
        assert(view.state == TaskState::succeeded);
        assert(view.result["payload"]["arch"] == "arm64");

        Json::Value reg(Json::objectValue);
        reg["action"] = "set-registry";
        reg["diskId"] = "disk_1";
        reg["key"] = "HKLM\\SOFTWARE\\Test";
        reg["name"] = "AllowTelemetry";
        reg["valueType"] = "REG_DWORD";
        reg["data"] = "0";
        assert(pkg::validate_windows_operation(reg)["valueType"] == "REG_DWORD");

        Json::Value disp(Json::objectValue);
        disp["action"] = "bcd-displayorder";
        disp["diskId"] = "disk_1";
        disp["objects"].append("{11111111-1111-1111-1111-111111111111}");
        disp["mode"] = "set";
        assert(pkg::validate_windows_operation(disp)["mode"] == "set");
    }

    // 6. Optional live smoke test with real wintool binary (WINTOOL_LIVE_BIN)
    if (const char* live_bin = std::getenv("WINTOOL_LIVE_BIN"); live_bin && *live_bin) {
        pkg::WindowsOperationContext live_ctx;
        live_ctx.tool_path = live_bin;
        pkg::WindowsOperationService live_svc(live_ctx);
        assert(live_svc.available());
        Json::Value req(Json::objectValue);
        req["action"] = "uup-updates";
        req["architecture"] = "arm64";
        req["limit"] = 2;
        const auto ref = tasks.submit(admin, {"windows_operation", "windows:uup-updates", 64u << 10, true, true},
            [&](TaskControl& ctl) { return live_svc.execute(admin, req, ctl); });
        TaskView view;
        for (int i = 0; i < 600; ++i) {
            view = tasks.get(admin, ref);
            if (task_terminal(view.state)) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        assert(view.state == TaskState::succeeded);
        assert(view.result["uupCatalog"]["items"].isArray());
        assert(!view.result["uupCatalog"]["items"].empty());
        std::cout << "LIVE uup-updates OK: top build="
                  << view.result["uupCatalog"]["items"][0]["build"].asString() << "\n";
    }

    fs::remove_all(tmp);
    std::cout << "windows_operation_contract: ALL PASSED\n";
    return 0;
}
