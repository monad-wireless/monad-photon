# monad-photon as a Particle Device OS application (route A, 2026-08-25).
#
# Built with:  make -C main PLATFORM=p2 MODULAR=n MONAD_MP=y APPDIR=<this dir>
# from a device-os checkout whose third_party/ambd_sdk/include.mk honours
# MONAD_MP (links lib_wlan_mp.a instead of lib_wlan.a).
#
# The monolithic image lands in system-part1 (0x08060000). Particle's MBR,
# KM0 part1 and bootloader stay untouched, so DFU always restores the board.

INCLUDE_DIRS += $(SOURCE_PATH)/src
CFLAGS += -DMONAD_HOST_DEVICEOS -DMONAD_PROBE_OFF_END=0x1000

# The register-hunt sources, unchanged from the SDK build.
CSRC += src/monad_entry.c
CSRC += src/monad_priv.c
CSRC += src/monad_illuminator.c
CSRC += src/monad_regprobe.c
CSRC += src/monad_psd.c
CSRC += src/monad_bb.c

# What the SDK's log_service provided and Device OS does not.
CSRC += monad_shim.c

# The Device OS host: setup()/loop(), UART console, radio bring-up.
CPPSRC += monad_app.cpp

# Only with the stock MP blob: Particle's lib_wlan.a already defines these.
ifeq ("$(MONAD_MP)","y")
CPPSRC += monad_stubs.cpp
CSRC += monad_wificfg.c
endif
