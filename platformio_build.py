"""Select platform source directories in the library's PlatformIO environment."""

Import("env")

platform = env.subst("$PIOPLATFORM")
source_filter = ["-<*>", "+<core/*.cpp>"]

if platform == "atmelavr":
    mcu = env.BoardConfig().get("build.mcu")
    if mcu != "atmega328p":
        raise ValueError("PuzzleBus AVR driver requires ATmega328P")
    source_filter.append("+<avr/*.cpp>")
elif platform == "espressif32":
    source_filter.append("+<esp32/*.cpp>")
elif platform != "native":
    raise ValueError("Unsupported PuzzleBus platform: " + platform)

env.Replace(SRC_FILTER=source_filter)
