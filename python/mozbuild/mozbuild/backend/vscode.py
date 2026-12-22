# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

import json
import os

from mozbuild.util import FileAvoidWrite

from .common import CommonBackend


class VisualStudioCodeBackend(CommonBackend):
    """Generate Visual Studio Code configuration files under <topsrcdir>/.vscode/."""

    def _init(self):
        CommonBackend._init(self)
        topsrcdir = self.environment.topsrcdir
        candidates = [
            os.path.dirname(self.environment.topobjdir),
            os.path.dirname(topsrcdir),
            topsrcdir,
        ]
        self._workspace_dir = topsrcdir
        for candidate in candidates:
            if os.path.exists(os.path.join(candidate, "mach")):
                self._workspace_dir = candidate
                break
        self._vscode_dir = os.path.join(self._workspace_dir, ".vscode")

    def consume_object(self, obj):
        return True

    def consume_finished(self):
        os.makedirs(self._vscode_dir, exist_ok=True)
        self._write_c_cpp_properties()
        self._write_launch()
        self._write_tasks()
        self._write_settings()

    def _write_json(self, filename, data):
        path = os.path.join(self._vscode_dir, filename)
        with FileAvoidWrite(path) as fh:
            fh.write(json.dumps(data, indent=2, sort_keys=True) + "\n")

    def _get_intellisense_mode(self):
        os_arch = self.environment.substs.get("OS_ARCH", "")
        cpu_arch = self.environment.substs.get("CPU_ARCH", "")
        arch = {
            "x86_64": "x64",
            "aarch64": "arm64",
            "arm": "arm",
        }.get(cpu_arch, "x86")
        if os_arch == "WINNT":
            return f"windows-msvc-{arch}"
        if os_arch == "Darwin":
            return f"macos-clang-{arch}"
        return f"linux-gcc-{arch}"

    def _get_binary_path(self):
        app_name = self.environment.substs["MOZ_APP_NAME"]
        os_arch = self.environment.substs.get("OS_ARCH", "")
        if os_arch == "WINNT":
            return os.path.join(
                self.environment.topobjdir, "dist", "bin", f"{app_name}.exe"
            )
        if os_arch == "Darwin":
            display_name = self.environment.substs.get("MOZ_APP_DISPLAYNAME", app_name)
            return os.path.join(
                self.environment.topobjdir,
                "dist",
                f"{display_name}.app",
                "Contents",
                "MacOS",
                app_name,
            )
        return os.path.join(self.environment.topobjdir, "dist", "bin", app_name)

    def _get_compiler_path(self):
        raw = (
            self.environment.substs.get("CXX")
            or self.environment.substs.get("CC")
            or ""
        )
        if isinstance(raw, (list, tuple)):
            parts = list(raw)
        else:
            parts = raw.split()
        # Strip compiler wrapper (e.g., ccache) and trailing flags.
        wrappers = ("ccache", "sccache", "distcc")
        for part in parts:
            if os.path.basename(part) in wrappers:
                continue
            if part.startswith("-"):
                continue
            return part
        return ""

    def _write_c_cpp_properties(self):
        compile_commands = os.path.join(
            self.environment.topobjdir, "compile_commands.json"
        )
        compiler_path = self._get_compiler_path()
        config = {
            "name": "UXP",
            "compileCommands": compile_commands,
            "intelliSenseMode": self._get_intellisense_mode(),
        }
        if compiler_path:
            config["compilerPath"] = compiler_path
        data = {
            "version": 4,
            "configurations": [config],
        }
        self._write_json("c_cpp_properties.json", data)

    def _write_launch(self):
        os_arch = self.environment.substs.get("OS_ARCH", "")
        app_name = self.environment.substs["MOZ_APP_NAME"]
        profile_dir = os.path.join(self.environment.topobjdir, "tmp", "profile-default")
        config = {
            "name": f"Debug {app_name}",
            "request": "launch",
            "program": self._get_binary_path(),
            "args": ["-no-remote", "-profile", profile_dir],
            "cwd": self.environment.topobjdir,
        }
        if os_arch == "WINNT":
            config["type"] = "cppvsdbg"
        elif os_arch == "Darwin":
            config["type"] = "cppdbg"
            config["MIMode"] = "lldb"
        else:
            config["type"] = "cppdbg"
            config["MIMode"] = "gdb"
        data = {
            "version": "0.2.0",
            "configurations": [config],
        }
        self._write_json("launch.json", data)

    def _write_tasks(self):
        os_arch = self.environment.substs.get("OS_ARCH", "")
        mach = os.path.join(self._workspace_dir, "mach")
        if os_arch == "WINNT":
            command = "python"
            base_args = [mach]
        else:
            command = mach
            base_args = []

        def make_task(label, args, is_default=False, group="build"):
            task = {
                "label": label,
                "type": "shell",
                "command": command,
                "args": base_args + args,
                "options": {
                    "cwd": self._workspace_dir,
                },
                "group": {
                    "kind": group,
                    "isDefault": is_default,
                }
                if is_default
                else group,
            }
            return task

        data = {
            "version": "2.0.0",
            "tasks": [
                make_task("mach build", ["build"], is_default=True, group="build"),
                make_task("mach build faster", ["build", "faster"], group="build"),
                make_task("mach clobber", ["clobber"], group="build"),
                make_task("mach package", ["package"], group="build"),
                make_task("mach run", ["run"], group="none"),
            ],
        }
        self._write_json("tasks.json", data)

    def _write_settings(self):
        path = os.path.join(self._vscode_dir, "settings.json")
        existing = {}
        if os.path.exists(path):
            try:
                with open(path, "r", encoding="utf-8") as fh:
                    existing = json.load(fh)
            except (OSError, ValueError):
                existing = {}

        compile_commands = os.path.join(
            self.environment.topobjdir, "compile_commands.json"
        )
        existing["C_Cpp.default.compileCommands"] = compile_commands

        watcher_exclude = existing.get("files.watcherExclude", {})
        watcher_exclude["**/obj-*/**"] = True
        existing["files.watcherExclude"] = watcher_exclude

        search_exclude = existing.get("search.exclude", {})
        search_exclude["**/obj-*"] = True
        existing["search.exclude"] = search_exclude

        self._write_json("settings.json", existing)
