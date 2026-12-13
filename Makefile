.DEFAULT_GOAL := all
CC := clang
LINK := lld-link
CFLAGS := --target=x86_64-pc-windows-msvc -std=c11 -O2 -ffreestanding -fno-builtin -fno-stack-protector -mno-red-zone -mgeneral-regs-only -Wall -Wextra -Werror
ifeq ($(VM_STORAGE),1)
CFLAGS += -DVORAMNIA_VM_STORAGE
ifeq ($(VORA_VM_FILES),1)
CFLAGS += -DVORA_VM_FILES
endif
ifeq ($(MOROS_VM_PREFS),1)
CFLAGS += -DMOROS_VM_PREFS
endif
endif
ifeq ($(VORA_NVME_FILES),1)
ifneq ($(VM_STORAGE),0)
$(error VORA_NVME_FILES requires VM_STORAGE=0)
endif
CFLAGS += -DVORA_NVME_FILES
ifeq ($(VORA_AMALGAM_FILES),1)
CFLAGS += -DVORA_AMALGAM_FILES
endif
endif
# Rebuild when storage mode changes, even without make clean.
.PHONY: FORCE
build/.mode: FORCE
	mkdir -p build
	@printf "%s\n" "$(VM_STORAGE):$(MOROS_VM_PREFS):$(VORA_VM_FILES):$(VORA_NVME_FILES):$(VORA_AMALGAM_FILES)" > build/.mode.new
	@cmp -s build/.mode.new $@ || cp build/.mode.new $@
	@rm -f build/.mode.new
SOURCES := files file_manager appearance moros_native moros_catalog moros_prefs moros_library_store moros_art moros_ui boot desktop graphics kernel memory pci input ps2 acpi interrupts vm timer state virtio_state app_format app_plan update_manifest offline_update
ifeq ($(VORA_NVME_FILES),1)
SOURCES += nvme_files
ifeq ($(VORA_AMALGAM_FILES),1)
SOURCES += amalgam
endif
endif
OBJECTS := $(addprefix build/,$(addsuffix .obj,$(SOURCES))) build/exceptions.obj build/cpu.obj
.PHONY: all test clean boot-test
all: build/voramnia.img
build/owner_icons.h: assets/moros-64.png assets/naroth-64.png assets/aether-64.png assets/approved-icons.json tools/embed_owner_icons.py
	python3 tools/embed_owner_icons.py $@
build/graphics.obj: build/owner_icons.h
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
	python3 tests/test_approved_vm_update.py
	python3 tests/test_thinkpad_inventory.py
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_state.c src/state.c src/desktop.c src/files.c src/file_manager.c src/appearance.c src/moros_native.c src/moros_catalog.c src/moros_prefs.c src/moros_library_store.c src/moros_art.c src/moros_ui.c -o build/test_state
	./build/test_state
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_notes.c src/state.c src/desktop.c src/files.c src/file_manager.c src/appearance.c src/moros_native.c src/moros_catalog.c src/moros_prefs.c src/moros_library_store.c src/moros_art.c src/moros_ui.c src/input.c src/graphics.c -o build/test_notes
	./build/test_notes
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_reclaim.c src/memory.c -o build/test_reclaim
	./build/test_reclaim
	cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_desktop.c src/desktop.c src/files.c src/file_manager.c src/appearance.c src/moros_native.c src/moros_catalog.c src/moros_prefs.c src/moros_library_store.c src/moros_art.c src/moros_ui.c src/graphics.c -o build/test_desktop
	./build/test_desktop
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_core.c src/memory.c src/pci.c src/acpi.c src/input.c src/desktop.c src/files.c src/file_manager.c src/appearance.c src/moros_native.c src/moros_catalog.c src/moros_prefs.c src/moros_library_store.c src/moros_art.c src/moros_ui.c src/graphics.c -o build/test_core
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
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_state.c src/state.c src/desktop.c src/files.c src/file_manager.c src/appearance.c src/moros_native.c src/moros_catalog.c src/moros_prefs.c src/moros_library_store.c src/moros_art.c src/moros_ui.c -o build/test_state
	./build/test_state
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_reclaim.c src/memory.c -o build/test_reclaim
	./build/test_reclaim
	python3 tools/boot_smoke.py
