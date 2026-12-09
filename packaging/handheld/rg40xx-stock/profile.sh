# Anbernic RG40XX, stock firmware: Ubuntu 22.04 (aarch64), SDL 2.0.12, Cortex-A53.
PROFILE_CFLAGS="-mcpu=cortex-a53 -include packaging/handheld/$PROFILE/sdl2-compat.h -DHANDHELD_GUIDE_MENU -DHANDHELD_PLAYER_MENU -DHANDHELD_VOLUME_DOWN=15 -DHANDHELD_VOLUME_UP=16"
PROFILE_FLAGS="FLAG_NETPLAY=1 FLAG_ESP=1"
PROFILE_GLIBC_MAX=2.35
# Functions newer than the firmware's SDL would stop the program from starting.
PROFILE_SDL_FORBIDDEN="SDL_(OpenURL|GameControllerGetSerial|GameControllerHasRumble|JoystickHasRumble|GetTicks64|RenderGeometry|GameControllerGetButton.*Symbol|GameControllerHasLED|JoystickHasLED)"
