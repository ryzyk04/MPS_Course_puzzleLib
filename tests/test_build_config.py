"""Check source selection without installing platform SDKs."""

import fnmatch
import json
from pathlib import Path
import runpy
import shutil
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
CORE = {"core/Protocol.cpp", "core/Node.cpp", "core/Master.cpp"}


class BuildEnvironment(dict):
    def __init__(self, platform, mcu="atmega328p"):
        super().__init__()
        self.platform = platform
        self.mcu = mcu

    def subst(self, variable):
        if variable != "$PIOPLATFORM":
            raise AssertionError(variable)
        return self.platform

    def BoardConfig(self):
        return {"build.mcu": self.mcu}

    def Replace(self, **settings):
        self.update(settings)


def selected_sources(environment):
    runpy.run_path(
        str(ROOT / "platformio_build.py"),
        init_globals={"env": environment, "Import": lambda name: None},
    )
    available = {
        source.relative_to(ROOT / "src").as_posix()
        for source in (ROOT / "src").rglob("*.cpp")
    }
    selected = set()
    for item in environment["SRC_FILTER"]:
        pattern = item[2:-1]
        matches = {name for name in available if fnmatch.fnmatchcase(name, pattern)}
        if item.startswith("+"):
            selected.update(matches)
        else:
            selected.difference_update(matches)
    return selected


class BuildConfigTests(unittest.TestCase):
    def test_avr_selects_core_and_avr_only(self):
        self.assertEqual(selected_sources(BuildEnvironment("atmelavr")),
                         CORE | {"avr/AvrTwi.cpp", "avr/Runtime.cpp"})

    def test_esp32_selects_core_and_esp32_only(self):
        self.assertEqual(selected_sources(BuildEnvironment("espressif32")),
                         CORE | {"esp32/EspIdf.cpp"})

    def test_esp32_uart_gateway_can_select_core_without_idf_driver(self):
        environment = BuildEnvironment("espressif32")
        environment.GetProjectOption = lambda name, default: "yes"
        self.assertEqual(selected_sources(environment), CORE)

    def test_native_selects_core_only(self):
        self.assertEqual(selected_sources(BuildEnvironment("native")), CORE)

    def test_unsupported_platform_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "Unsupported"):
            selected_sources(BuildEnvironment("unknown"))

    def test_unsupported_avr_mcu_is_rejected(self):
        for mcu in ("atmega2560", "", None):
            with self.subTest(mcu=mcu), self.assertRaisesRegex(ValueError, "ATmega328P"):
                selected_sources(BuildEnvironment("atmelavr", mcu))

    def test_manifest_uses_the_selection_script_and_public_headers(self):
        manifest = json.loads((ROOT / "library.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["build"]["includeDir"], "include")
        self.assertEqual(manifest["build"]["srcDir"], "src")
        self.assertEqual(manifest["build"]["extraScript"], "platformio_build.py")
        self.assertNotIn("srcFilter", manifest["build"])
        self.assertTrue((ROOT / "include" / "PuzzleBus" / "Config.h").is_file())

    def test_platform_sources_do_not_use_preprocessor_selection(self):
        for relative in ("src/avr/AvrTwi.cpp", "src/esp32/EspIdf.cpp",
                         "include/PuzzleBus/AvrTwi.h", "include/PuzzleBus/EspIdf.h"):
            with self.subTest(file=relative):
                text = (ROOT / relative).read_text(encoding="utf-8")
                self.assertNotIn("__AVR__", text)
                self.assertNotIn("ESP_PLATFORM", text)

    @unittest.skipUnless(shutil.which("cmake"), "CMake is not installed")
    def test_idf_component_registers_only_core_and_esp32(self):
        result = subprocess.run(
            ["cmake", "-P", str(ROOT / "tests" / "check_cmake_component.cmake")],
            capture_output=True, text=True, timeout=30, check=False,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)
