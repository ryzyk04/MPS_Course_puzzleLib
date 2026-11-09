"""Select platform source directories in the library's PlatformIO environment."""

Import("env")

option = getattr(env, "GetProjectOption", lambda name, default: default)
core_only = option("custom_puzzle_bus_core_only", "no") == "yes"

platform = env.subst("$PIOPLATFORM")
source_filter = ["-<*>", "+<core/*.cpp>"]

if platform == "atmelavr":
    mcu = env.BoardConfig().get("build.mcu")
    if mcu != "atmega328p":
        raise ValueError("PuzzleBus AVR driver requires ATmega328P")
    source_filter.append("+<avr/*.cpp>")
elif platform == "espressif32":
    if not core_only:
        source_filter.append("+<esp32/*.cpp>")
elif platform != "native":
    raise ValueError("Unsupported PuzzleBus platform: " + platform)

env.Replace(SRC_FILTER=source_filter)
