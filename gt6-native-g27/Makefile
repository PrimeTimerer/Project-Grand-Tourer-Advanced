CC ?= cc
CXX ?= c++
CFLAGS ?= -std=c11 -O2 -g -Wall -Wextra -Wpedantic
CXXFLAGS ?= -std=c++17 -O2 -g -Wall -Wextra -Wpedantic

.PHONY: test integration-test source-integration-check source-sdl-check clean

test: tests/test_pad_ldd tests/test_ffb_core tests/test_vusb_g27 tests/test_wheel_bus tests/test_lv2_usb_bridge tests/test_lv2_usb_sparse tests/test_lv2_usb_abi tests/test_lv2_usb_sync tests/test_hle_usb_bridge tests/test_ffb_pump tests/test_sdl_ffb_backend tests/test_usb_to_motor tests/test_g29_input tests/test_hle_nid_trace tests/test_hle_registration_inert tests/test_hle_registration_abi tests/test_perf_metrics
	./tests/test_pad_ldd
	./tests/test_ffb_core
	./tests/test_vusb_g27
	./tests/test_wheel_bus
	./tests/test_lv2_usb_bridge
	./tests/test_lv2_usb_sparse
	./tests/test_lv2_usb_abi
	./tests/test_lv2_usb_sync
	./tests/test_hle_usb_bridge
	./tests/test_ffb_pump
	./tests/test_sdl_ffb_backend
	./tests/test_usb_to_motor
	./tests/test_g29_input
	./tests/test_hle_nid_trace
	./tests/test_hle_registration_inert
	./tests/test_hle_registration_abi
	./tests/test_perf_metrics

# The USB host binding and HLE registration are otherwise absent from the
# mock-driven tests. Compile their actual source with the pinned ps3recomp
# headers to catch API and include drift without needing game-generated code.
# This is a POSIX syntax smoke check, NOT a Windows link/build validation.
source-integration-check:
	$(CC) $(CFLAGS) -Werror=implicit-function-declaration -D_GNU_SOURCE \
		-DGT6_NATIVE_G27_INTEGRATION=1 -DGT6_NATIVE_G27_HLE_ABI_COMPLETE=1 \
		-DGT6_USB_COALESCE=1 -DGT6_USB_QPC_CLOCK=1 \
		-I../ps3recomp/include -I../ps3recomp/runtime/ppu \
		-I../ps3recomp/runtime/syscalls -I. -Iintegration -fsyntax-only \
		integration/gt6_native_runtime.c integration/gt6_hle_registration.c

# SDL2_HEADERS_ROOT points to a directory containing SDL2/SDL.h. Use official
# SDL2 headers here, not the much smaller fake SDL tests header. This tests
# both the patched real cellPad integration and real FFB type declarations.
# It is a Linux syntax check, not a Windows compiler or link test.
source-sdl-check:
	@test -f "$(SDL2_HEADERS_ROOT)/SDL2/SDL.h" || \
		{ echo "Set SDL2_HEADERS_ROOT to an include root with SDL2/SDL.h"; exit 1; }
	$(CC) $(CFLAGS) -Werror=implicit-function-declaration \
		-D_GNU_SOURCE -DPS3RECOMP_PAD_USE_SDL2=1 \
		-DGT6_NATIVE_G27_INTEGRATION=1 -DGT6_USB_QPC_CLOCK=1 \
		-I"$(SDL2_HEADERS_ROOT)" -I../ps3recomp/include \
		-I../ps3recomp/runtime/ppu -I../ps3recomp/runtime/syscalls \
		-I. -Iintegration -fsyntax-only ../ps3recomp/libs/input/cellPad.c \
		sdl_ffb_backend.c
	@for t in test_native_host_shutdown test_native_g29_scan; do \
		$(CC) $(CFLAGS) -Werror=implicit-function-declaration \
			-D_GNU_SOURCE -DPS3RECOMP_PAD_USE_SDL2=1 \
			-DGT6_NATIVE_G27_INTEGRATION=1 -DGT6_USB_QPC_CLOCK=1 \
			-DGT6_PAD_SOURCE='"../../ps3recomp/libs/input/cellPad.c"' \
			-I"$(SDL2_HEADERS_ROOT)" -I../ps3recomp/include \
			-I../ps3recomp/runtime/ppu -I../ps3recomp/runtime/syscalls \
			-I. -Iintegration -ffunction-sections -fdata-sections \
			-Wl,--gc-sections -o tests/$$t tests/$$t.c || exit 1; \
		./tests/$$t || exit 1; \
	done

# Tests actual patched ps3recomp allocator code, not just the model. This
# requires running tools/apply_native_g27_patches.py first on a clean submodule.
# The fixture uses mmap/MAP_NORESERVE and is intended for Linux CI.
integration-test: source-integration-check tests/test_guest_descriptor_allocator_integration
	./tests/test_guest_descriptor_allocator_integration

tests/test_guest_descriptor_allocator_integration: tests/test_guest_descriptor_allocator.c ../ps3recomp/runtime/syscalls/sys_memory.c
	$(CC) $(CFLAGS) -D_GNU_SOURCE -ffunction-sections -fdata-sections \
		-I../ps3recomp/include -I../ps3recomp/runtime/syscalls \
		../ps3recomp/runtime/syscalls/sys_memory.c \
		tests/test_guest_descriptor_allocator.c -Wl,--gc-sections -o $@

tests/test_pad_ldd: pad_ldd.c pad_ldd.h tests/test_pad_ldd.c
	$(CC) $(CFLAGS) -o $@ pad_ldd.c tests/test_pad_ldd.c

tests/test_hle_nid_trace: tests/test_hle_nid_trace.cpp integration/gt6_usb_hle_trace.h
	$(CXX) $(CXXFLAGS) -o $@ tests/test_hle_nid_trace.cpp

tests/test_perf_metrics: perf_metrics.c perf_metrics.h tests/test_perf_metrics.c tests/fake_win/windows.h
	$(CC) $(CFLAGS) -DGT6_PERF=1 -DGT6_USB_QPC_CLOCK=1 -I. -Itests/fake_win \
		-o $@ perf_metrics.c tests/test_perf_metrics.c

tests/test_hle_registration_inert: integration/gt6_hle_registration.c integration/gt6_hle_registration.h tests/test_hle_registration.c tests/fake_ppu/ppu_context.h
	$(CC) $(CFLAGS) -I. -Itests/fake_ppu -o $@ integration/gt6_hle_registration.c tests/test_hle_registration.c

tests/test_hle_registration_abi: integration/gt6_hle_registration.c integration/gt6_hle_registration.h tests/test_hle_registration.c tests/fake_ppu/ppu_context.h
	$(CC) $(CFLAGS) -DGT6_NATIVE_G27_HLE_ABI_COMPLETE -I. -Itests/fake_ppu -o $@ integration/gt6_hle_registration.c tests/test_hle_registration.c

tests/test_ffb_core: ffb_core.c ffb_core.h tests/test_ffb_core.c
	$(CC) $(CFLAGS) -o $@ ffb_core.c tests/test_ffb_core.c

tests/test_vusb_g27: ffb_core.c ffb_core.h vusb_g27.c vusb_g27.h tests/test_vusb_g27.c
	$(CC) $(CFLAGS) -o $@ ffb_core.c vusb_g27.c tests/test_vusb_g27.c

tests/test_wheel_bus: ffb_core.c ffb_core.h vusb_g27.c vusb_g27.h wheel_bus.c wheel_bus.h tests/test_wheel_bus.c
	$(CC) $(CFLAGS) -o $@ ffb_core.c vusb_g27.c wheel_bus.c tests/test_wheel_bus.c

tests/test_lv2_usb_bridge: ffb_core.c ffb_core.h vusb_g27.c vusb_g27.h wheel_bus.c wheel_bus.h lv2_usb_bridge.c lv2_usb_bridge.h tests/test_lv2_usb_bridge.c
	$(CC) $(CFLAGS) -o $@ ffb_core.c vusb_g27.c wheel_bus.c lv2_usb_bridge.c tests/test_lv2_usb_bridge.c

tests/test_lv2_usb_sparse: ffb_core.c ffb_core.h vusb_g27.c vusb_g27.h wheel_bus.c wheel_bus.h lv2_usb_bridge.c lv2_usb_bridge.h tests/test_lv2_usb_sparse.c
	$(CC) $(CFLAGS) -o $@ ffb_core.c vusb_g27.c wheel_bus.c lv2_usb_bridge.c tests/test_lv2_usb_sparse.c

tests/test_lv2_usb_abi: ffb_core.c ffb_core.h vusb_g27.c vusb_g27.h wheel_bus.c wheel_bus.h lv2_usb_bridge.c lv2_usb_bridge.h lv2_usb_abi.c lv2_usb_abi.h tests/test_lv2_usb_abi.c
	$(CC) $(CFLAGS) -o $@ ffb_core.c vusb_g27.c wheel_bus.c lv2_usb_bridge.c lv2_usb_abi.c tests/test_lv2_usb_abi.c

tests/test_lv2_usb_sync: ffb_core.c ffb_core.h vusb_g27.c vusb_g27.h wheel_bus.c wheel_bus.h lv2_usb_bridge.c lv2_usb_bridge.h lv2_usb_abi.c lv2_usb_abi.h hle_usb_bridge.c hle_usb_bridge.h lv2_usb_sync.c lv2_usb_sync.h ffb_pump.c ffb_pump.h tests/test_lv2_usb_sync.c
	$(CC) $(CFLAGS) -pthread -o $@ ffb_core.c vusb_g27.c wheel_bus.c lv2_usb_bridge.c lv2_usb_abi.c hle_usb_bridge.c lv2_usb_sync.c ffb_pump.c tests/test_lv2_usb_sync.c

tests/test_hle_usb_bridge: ffb_core.c ffb_core.h vusb_g27.c vusb_g27.h wheel_bus.c wheel_bus.h lv2_usb_bridge.c lv2_usb_bridge.h hle_usb_bridge.c hle_usb_bridge.h lv2_usb_abi.c lv2_usb_abi.h lv2_usb_sync.c lv2_usb_sync.h ffb_pump.c ffb_pump.h tests/test_hle_usb_bridge.c
	$(CC) $(CFLAGS) -pthread -o $@ ffb_core.c vusb_g27.c wheel_bus.c lv2_usb_bridge.c lv2_usb_abi.c hle_usb_bridge.c lv2_usb_sync.c ffb_pump.c tests/test_hle_usb_bridge.c

tests/test_ffb_pump: ffb_core.c ffb_core.h ffb_pump.c ffb_pump.h tests/test_ffb_pump.c
	$(CC) $(CFLAGS) -o $@ ffb_core.c ffb_pump.c tests/test_ffb_pump.c

# Compile against a test-only SDL2 shim: no G29 and no system SDL2 needed.
tests/test_sdl_ffb_backend: sdl_ffb_backend.c sdl_ffb_backend.h ffb_pump.h tests/test_sdl_ffb_backend.c tests/fake_sdl/SDL2/SDL.h
	$(CC) $(CFLAGS) -Itests/fake_sdl -o $@ sdl_ffb_backend.c tests/test_sdl_ffb_backend.c

tests/test_usb_to_motor: ffb_core.c ffb_core.h vusb_g27.c vusb_g27.h wheel_bus.c wheel_bus.h lv2_usb_bridge.c lv2_usb_bridge.h ffb_pump.c ffb_pump.h tests/test_usb_to_motor.c
	$(CC) $(CFLAGS) -o $@ ffb_core.c vusb_g27.c wheel_bus.c lv2_usb_bridge.c ffb_pump.c tests/test_usb_to_motor.c

tests/test_g29_input: g29_input.c g29_input.h vusb_g27.h tests/test_g29_input.c
	$(CC) $(CFLAGS) -o $@ g29_input.c tests/test_g29_input.c

clean:
	$(RM) tests/test_pad_ldd tests/test_ffb_core tests/test_vusb_g27 tests/test_wheel_bus tests/test_lv2_usb_bridge tests/test_lv2_usb_sparse tests/test_lv2_usb_abi tests/test_lv2_usb_sync tests/test_hle_usb_bridge tests/test_ffb_pump tests/test_sdl_ffb_backend tests/test_usb_to_motor tests/test_g29_input tests/test_hle_nid_trace tests/test_hle_registration_inert tests/test_hle_registration_abi tests/test_perf_metrics tests/test_guest_descriptor_allocator_integration tests/test_native_host_shutdown tests/test_native_g29_scan
