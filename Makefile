.DEFAULT_GOAL := all
CC := clang
LINK := lld-link
CFLAGS := --target=x86_64-pc-windows-msvc -std=c11 -O2 -ffreestanding -fno-builtin -fno-stack-protector -mno-red-zone -mgeneral-regs-only -Wall -Wextra -Werror
ifeq ($(USB_TRIAL),1)
ifneq ($(VM_STORAGE),)
ifneq ($(VM_STORAGE),0)
$(error USB_TRIAL must not enable VM storage)
endif
endif
CFLAGS += -DVORAMNIA_USB_TRIAL
endif
ifeq ($(VM_STORAGE),1)
CFLAGS += -DVORAMNIA_VM_STORAGE
endif
ifeq ($(RELAY_LAB),1)
ifneq ($(USB_TRIAL),1)
$(error RELAY_LAB is a virtual USB test only; specify USB_TRIAL=1)
endif
CFLAGS += -DVORAMNIA_RELAY_LAB
endif
# Rebuild when storage mode changes, even without make clean.
.PHONY: FORCE
build/.mode: FORCE
	mkdir -p build
	@printf "%s:%s:%s\n" "$(VM_STORAGE)" "$(USB_TRIAL)" "$(RELAY_LAB)" > build/.mode.new
	@cmp -s build/.mode.new $@ || cp build/.mode.new $@
	@rm -f build/.mode.new
SOURCES := boot desktop graphics kernel memory pci input ps2 acpi interrupts vm timer state virtio_state app_format app_plan update_manifest offline_update
ifeq ($(USB_TRIAL),1)
SOURCES += usb_trial_menu report_qr
endif
ifeq ($(RELAY_LAB),1)
SOURCES += uefi_relay_lab
endif
OBJECTS := $(addprefix build/,$(addsuffix .obj,$(SOURCES))) build/exceptions.obj build/cpu.obj
.PHONY: all test clean boot-test
all: build/voramnia.img
build/%.obj: src/%.c $(wildcard src/*.h) build/.mode
	mkdir -p build/EFI/BOOT
	$(CC) $(CFLAGS) -c $< -o $@
build/%.obj: src/%.S
	mkdir -p build/EFI/BOOT
	$(CC) --target=x86_64-pc-windows-msvc -c $< -o $@
build/EFI/BOOT/BOOTX64.EFI: $(OBJECTS)
	$(LINK) /subsystem:efi_application /entry:efi_main /nodefaultlib /machine:x64 /dynamicbase /timestamp:0 /out:$@ $(OBJECTS)
build/voramnia.img: build/EFI/BOOT/BOOTX64.EFI tools/mkimage.py
	python3 tools/mkimage.py $< $@
test: all
	python3 tests/test_gate.py
	python3 tests/test_try_voramnia.py
	python3 tests/test_owner_vm.py
	python3 tests/test_signed_vm_update.py
	python3 tests/test_thinkpad_inventory.py
	python3 tests/test_thinkpad_usb.py
	python3 tests/test_thinkpad_trial4.py
	python3 tests/test_thinkpad_input_report.py
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_report_qr.c src/report_qr.c -o build/test_report_qr
	./build/test_report_qr > build/test_report_qr.pgm
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_state.c src/state.c src/desktop.c -o build/test_state
	./build/test_state
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_notes.c src/state.c src/desktop.c src/input.c src/graphics.c -o build/test_notes
	./build/test_notes
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_reclaim.c src/memory.c -o build/test_reclaim
	./build/test_reclaim
	cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_desktop.c src/desktop.c src/graphics.c -o build/test_desktop
	./build/test_desktop
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_core.c src/memory.c src/pci.c src/acpi.c src/input.c src/desktop.c src/graphics.c -o build/test_core
	./build/test_core
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_vm.c src/vm.c src/acpi.c -o build/test_vm
	./build/test_vm
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_app_format.c src/app_format.c -o build/test_app_format
	./build/test_app_format
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_app_plan.c src/app_plan.c src/app_format.c -o build/test_app_plan
	./build/test_app_plan
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_update_policy.c -o build/test_update_policy
	./build/test_update_policy
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_update_manifest.c src/update_manifest.c -o build/test_update_manifest
	./build/test_update_manifest
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_offline_update.c src/offline_update.c src/update_manifest.c -o build/test_offline_update
	./build/test_offline_update
	python3 tests/test_offline_mailbox.py
	python3 tests/test_image.py build/voramnia.img build/EFI/BOOT/BOOTX64.EFI
clean:
	rm -rf build
boot-test: all
	python3 tests/test_gate.py
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_state.c src/state.c src/desktop.c -o build/test_state
	./build/test_state
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_reclaim.c src/memory.c -o build/test_reclaim
	./build/test_reclaim
	python3 tools/boot_smoke.py
