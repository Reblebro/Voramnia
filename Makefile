.DEFAULT_GOAL := all
CC := clang
LINK := lld-link
MONOCYPHER_DIR ?= third_party/monocypher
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
ifeq ($(SIGNED_RELAY_LAB),1)
ifneq ($(RELAY_LAB),1)
$(error SIGNED_RELAY_LAB requires RELAY_LAB=1 and USB_TRIAL=1)
endif
ifndef MONOCYPHER_DIR
$(error Set MONOCYPHER_DIR to the extracted Monocypher 4.0.2 source directory)
endif
ifndef LAB_KEY_H
$(error Set LAB_KEY_H to the test public-key header)
endif
CFLAGS += -DVORAMNIA_SIGNED_RELAY_LAB -DVORA_LAB_KEY_H='"$(LAB_KEY_H)"'
endif
ifeq ($(LAB_CANDIDATE),1)
ifneq ($(USB_TRIAL),1)
$(error LAB_CANDIDATE is a virtual USB test only)
endif
CFLAGS += -DVORAMNIA_LAB_CANDIDATE
endif
ifeq ($(FIRMWARE_DESKTOP),1)
ifneq ($(USB_TRIAL),1)
$(error FIRMWARE_DESKTOP requires USB_TRIAL=1)
endif
ifneq ($(RELAY_LAB),)
$(error Do not combine the physical input trial and relay lab)
endif
CFLAGS += -DVORAMNIA_FIRMWARE_DESKTOP
endif
ifeq ($(NATIVE_8265_LAB),1)
ifneq ($(USB_TRIAL):$(FIRMWARE_DESKTOP):$(RELAY_LAB),1::)
$(error NATIVE_8265_LAB requires USB_TRIAL=1 and no firmware desktop or relay)
endif
CFLAGS += -DVORAMNIA_NATIVE_8265_LAB
endif
ifeq ($(NATIVE_8265_TRIAL),1)
ifneq ($(NATIVE_8265_LAB):$(LAB_CANDIDATE),1:)
$(error NATIVE_8265_TRIAL requires NATIVE_8265_LAB=1 and no relay candidate)
endif
CFLAGS += -DVORAMNIA_NATIVE_8265_TRIAL
endif
ifeq ($(DMA_8265_PREFLIGHT),1)
ifneq ($(NATIVE_8265_TRIAL),1)
$(error DMA_8265_PREFLIGHT requires NATIVE_8265_TRIAL=1)
endif
CFLAGS += -DVORAMNIA_8265_DMA_PREFLIGHT
endif
ifeq ($(INIT_8265_TRIAL),1)
ifneq ($(DMA_8265_PREFLIGHT),1)
$(error INIT_8265_TRIAL requires DMA_8265_PREFLIGHT=1)
endif
CFLAGS += -DVORAMNIA_8265_INIT_TRIAL
endif
ifeq ($(NATIVE_8265_COMMAND_LAB),1)
ifneq ($(INIT_8265_TRIAL):$(VM_STORAGE),1:)
$(error NATIVE_8265_COMMAND_LAB requires the one-boot INIT trial with no VM storage)
endif
CFLAGS += -DVORAMNIA_8265_COMMAND_LAB
endif
ifeq ($(NATIVE_8265_CAL_LAB),1)
ifneq ($(NATIVE_8265_COMMAND_LAB),1)
$(error NATIVE_8265_CAL_LAB requires NATIVE_8265_COMMAND_LAB=1)
endif
CFLAGS += -DVORAMNIA_8265_CAL_LAB
ifneq ($(NATIVE_8265_RUNTIME_LAB),1)
CFLAGS += -DVORAMNIA_8265_CAL_INIT_ONLY
endif
endif
ifeq ($(NATIVE_8265_RUNTIME_LAB),1)
ifneq ($(NATIVE_8265_CAL_LAB),1)
$(error NATIVE_8265_RUNTIME_LAB requires NATIVE_8265_CAL_LAB=1)
endif
CFLAGS += -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_RUNTIME_ONLY
endif
ifeq ($(NATIVE_8265_SURVEY_LAB),1)
ifneq ($(NATIVE_8265_RUNTIME_LAB),1)
$(error NATIVE_8265_SURVEY_LAB requires NATIVE_8265_RUNTIME_LAB=1)
endif
CFLAGS += -DVORAMNIA_8265_SURVEY_LAB
endif
ifeq ($(NATIVE_8265_ROUTE_DETAIL_LAB),1)
ifneq ($(NATIVE_8265_SURVEY_LAB),1)
$(error NATIVE_8265_ROUTE_DETAIL_LAB requires NATIVE_8265_SURVEY_LAB=1)
endif
CFLAGS += -DVORAMNIA_8265_ROUTE_DETAIL_LAB
endif
ifeq ($(NATIVE_8265_FIXED_SLOT_LAB),1)
ifneq ($(NATIVE_8265_ROUTE_DETAIL_LAB),1)
$(error NATIVE_8265_FIXED_SLOT_LAB requires NATIVE_8265_ROUTE_DETAIL_LAB=1)
endif
CFLAGS += -DVORAMNIA_8265_FIXED_SLOT_LAB
endif
ifeq ($(NATIVE_8265_BRIDGE_IRQ_LAB),1)
ifneq ($(NATIVE_8265_FIXED_SLOT_LAB),1)
$(error NATIVE_8265_BRIDGE_IRQ_LAB requires NATIVE_8265_FIXED_SLOT_LAB=1)
endif
CFLAGS += -DVORAMNIA_8265_BRIDGE_IRQ_LAB
endif
ifeq ($(NATIVE_8265_CONTINUE_LAB),1)
ifneq ($(NATIVE_8265_BRIDGE_IRQ_LAB),1)
$(error NATIVE_8265_CONTINUE_LAB requires NATIVE_8265_BRIDGE_IRQ_LAB=1)
endif
CFLAGS += -DVORAMNIA_8265_CONTINUE_LAB
endif
ifeq ($(NATIVE_8265_JOIN_LAB),1)
ifneq ($(NATIVE_8265_CONTINUE_LAB),1)
$(error NATIVE_8265_JOIN_LAB requires NATIVE_8265_CONTINUE_LAB=1)
endif
CFLAGS += -DVORAMNIA_8265_JOIN_LAB
endif
ifeq ($(NATIVE_8265_ACTIVE_JOIN_LAB),1)
ifneq ($(NATIVE_8265_JOIN_LAB),1)
$(error NATIVE_8265_ACTIVE_JOIN_LAB requires NATIVE_8265_JOIN_LAB=1)
endif
CFLAGS += -DVORAMNIA_8265_ACTIVE_JOIN_LAB
endif
ifeq ($(NATIVE_8265_NET_UPDATE_LAB),1)
ifneq ($(NATIVE_8265_ACTIVE_JOIN_LAB),1)
$(error NATIVE_8265_NET_UPDATE_LAB requires NATIVE_8265_ACTIVE_JOIN_LAB=1)
endif
UPDATE_URL ?= http://192.168.1.10:8080/voramnia/
CFLAGS += -DVORAMNIA_8265_NET_UPDATE_LAB -DVORAMNIA_UPDATE_URL='"$(UPDATE_URL)"'
endif
ifeq ($(NATIVE_8265_PERSIST_UPDATE_LAB),1)
ifneq ($(NATIVE_8265_NET_UPDATE_LAB),1)
$(error NATIVE_8265_PERSIST_UPDATE_LAB requires NATIVE_8265_NET_UPDATE_LAB=1)
endif
ifneq ($(SIGNED_USB_UPDATE),1)
$(error NATIVE_8265_PERSIST_UPDATE_LAB requires SIGNED_USB_UPDATE=1)
endif
CFLAGS += -DVORAMNIA_8265_PERSIST_UPDATE_LAB
endif
ifeq ($(SIGNED_USB_UPDATE),1)
ifneq ($(USB_TRIAL),1)
$(error SIGNED_USB_UPDATE requires USB_TRIAL=1)
endif
ifneq ($(VM_STORAGE),)
ifneq ($(VM_STORAGE),0)
$(error SIGNED_USB_UPDATE requires no VM storage)
endif
endif
ifeq ($(RELAY_LAB),1)
$(error SIGNED_USB_UPDATE must not be combined with RELAY_LAB)
endif
ifeq ($(NATIVE_8265_TRIAL),1)
ifneq ($(NATIVE_8265_PERSIST_UPDATE_LAB),1)
$(error SIGNED_USB_UPDATE must include the USB boot menu, not the native trial)
endif
endif
CFLAGS += -DVORAMNIA_SIGNED_USB_UPDATE
endif
# Rebuild when storage mode changes, even without make clean.
.PHONY: FORCE
build/.mode: FORCE
	mkdir -p build
	@printf "%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s\n" "$(VM_STORAGE)" "$(USB_TRIAL)" "$(RELAY_LAB)" "$(SIGNED_RELAY_LAB)" "$(LAB_CANDIDATE)" "$(LAB_KEY_H)" "$(FIRMWARE_DESKTOP)" "$(NATIVE_8265_LAB)" "$(NATIVE_8265_TRIAL)" "$(DMA_8265_PREFLIGHT)" "$(INIT_8265_TRIAL)" "$(NATIVE_8265_COMMAND_LAB)" "$(NATIVE_8265_CAL_LAB)" "$(NATIVE_8265_RUNTIME_LAB)" "$(NATIVE_8265_SURVEY_LAB)" "$(NATIVE_8265_ROUTE_DETAIL_LAB)" "$(NATIVE_8265_FIXED_SLOT_LAB)" "$(NATIVE_8265_BRIDGE_IRQ_LAB)" "$(NATIVE_8265_CONTINUE_LAB)" "$(SIGNED_USB_UPDATE)" "$(NATIVE_8265_JOIN_LAB)" "$(NATIVE_8265_ACTIVE_JOIN_LAB)" "$(NATIVE_8265_NET_UPDATE_LAB)" "$(NATIVE_8265_PERSIST_UPDATE_LAB)" > build/.mode.new
	@cmp -s build/.mode.new $@ || cp build/.mode.new $@
	@rm -f build/.mode.new
SOURCES := boot desktop graphics kernel memory pci input ps2 acpi interrupts vm timer state virtio_state app_format app_plan update_manifest offline_update
ifeq ($(USB_TRIAL),1)
SOURCES += usb_trial_menu report_qr
endif
ifeq ($(RELAY_LAB),1)
SOURCES += uefi_relay_lab
endif
ifeq ($(SIGNED_RELAY_LAB),1)
SOURCES += uefi_signed_offer
build/uefi_relay_lab.obj: $(LAB_KEY_H)
endif
ifeq ($(SIGNED_USB_UPDATE),1)
SOURCES += signed_update uefi_signed_update persist_update
ifeq ($(NATIVE_8265_RUNTIME_LAB),1)
else
SOURCES += freestanding_fill
endif
endif
ifneq ($(filter 1,$(SIGNED_RELAY_LAB) $(SIGNED_USB_UPDATE) $(NATIVE_8265_NET_UPDATE_LAB)),)
CFLAGS += -I$(MONOCYPHER_DIR)/src -I$(MONOCYPHER_DIR)/src/optional
LAB_OBJECTS := build/monocypher.obj build/monocypher-ed25519.obj
build/monocypher.obj: $(MONOCYPHER_DIR)/src/monocypher.c build/.mode
	$(CC) $(CFLAGS) -c $< -o $@
build/monocypher-ed25519.obj: $(MONOCYPHER_DIR)/src/optional/monocypher-ed25519.c build/.mode
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(FIRMWARE_DESKTOP),1)
SOURCES += uefi_desktop uefi_usb_mouse iwl8265_probe
endif
ifeq ($(NATIVE_8265_LAB),1)
SOURCES += uefi_iwl8265_native iwl8265_native
endif
ifeq ($(NATIVE_8265_TRIAL),1)
SOURCES += native_wifi_trial native_wifi_time native_wifi_timer iwl8265_native_clock iwl8265_probe
endif
ifeq ($(DMA_8265_PREFLIGHT),1)
SOURCES += dmar_native_preflight dmar_guard iwl8265_native_platform
endif
ifeq ($(INIT_8265_TRIAL),1)
SOURCES += native_init_trial pcie_ecam pcie_aer_read iwl8265_route iwl8265_fw_profile uefi_8265_firmware iwl8265_link iwl8265_native_dma iwl8265_fh_transport iwl8265_boot_core iwl8265_fw iwl8265_upload iwl8265_rx iwl8265_legacy_rx
endif
ifeq ($(NATIVE_8265_COMMAND_LAB),1)
SOURCES += iwl8265_init_session iwl8265_cmd_bus iwl8265_cmd_hw iwl8265_init_rx iwl8265_command iwl8265_nvm iwl8265_scan_board
endif
ifeq ($(NATIVE_8265_CAL_LAB),1)
SOURCES += iwl8265_calibration
endif
ifeq ($(NATIVE_8265_RUNTIME_LAB),1)
SOURCES += iwl8265_runtime_session iwl8265_paging freestanding_fill
endif
ifeq ($(NATIVE_8265_SURVEY_LAB),1)
SOURCES += iwl8265_survey_transport iwl8265_scan iwl8265_scan_rx
endif
ifeq ($(NATIVE_8265_JOIN_LAB),1)
SOURCES += wifi_credentials wifi_crypto wifi_join wifi_dhcp wifi_dns wifi_net native_join_input
endif
ifeq ($(NATIVE_8265_ACTIVE_JOIN_LAB),1)
SOURCES += iwl8265_join_transport
endif
ifeq ($(NATIVE_8265_NET_UPDATE_LAB),1)
SOURCES += wifi_update native_update_store
ifneq ($(SIGNED_USB_UPDATE),1)
SOURCES += uefi_signed_update signed_update
endif
endif
OBJECTS := $(LAB_OBJECTS) $(addprefix build/,$(addsuffix .obj,$(SOURCES))) build/exceptions.obj build/cpu.obj
.PHONY: all test clean boot-test test-persist-update-fat
all: build/voramnia.img
# Offline one-boot wrapper. External payloads must be specified and pinned.
# The normal EFI and signed USB update paths never select this build target.
build/trial-once-menu.efi: FORCE src/uefi_trial_once.c tools/embed_trial_once.py $(wildcard src/*.h)
	mkdir -p build/trial-once
	python3 tools/embed_trial_once.py --stable "$(TRIAL_STABLE)" --test "$(TRIAL_CANDIDATE)" --test-sha256 "$(TRIAL_CANDIDATE_SHA)" --out build/trial-once/trial_once_images.h
	$(CC) $(CFLAGS) -Ibuild/trial-once -c src/uefi_trial_once.c -o build/trial-once/chooser.obj
	$(CC) $(CFLAGS) -c src/update_manifest.c -o build/trial-once/hash.obj
	$(LINK) /subsystem:efi_application /entry:efi_main /nodefaultlib /machine:x64 /dynamicbase /timestamp:0 /out:$@ build/trial-once/chooser.obj build/trial-once/hash.obj
build/trial-once-fixture.efi: tests/uefi_trial_once_fixture.c $(wildcard src/*.h)
	mkdir -p build/trial-once
	$(CC) $(CFLAGS) -Isrc -c $< -o build/trial-once/fixture.obj
	$(LINK) /subsystem:efi_application /entry:efi_main /nodefaultlib /machine:x64 /dynamicbase /timestamp:0 /out:$@ build/trial-once/fixture.obj
build/trial-8265-clock.efi: src/uefi_8265_clock_trial.c src/iwl8265_probe.c src/report_qr.c $(wildcard src/*.h)
	mkdir -p build/trial-8265
	$(CC) $(CFLAGS) -DVORAMNIA_FIRMWARE_DESKTOP -DVORAMNIA_TEST_IWL8265_HANDOFF -c src/uefi_8265_clock_trial.c -o build/trial-8265/clock.obj
	$(CC) $(CFLAGS) -DVORAMNIA_FIRMWARE_DESKTOP -DVORAMNIA_TEST_IWL8265_HANDOFF -c src/iwl8265_probe.c -o build/trial-8265/probe.obj
	$(CC) $(CFLAGS) -c src/report_qr.c -o build/trial-8265/qr.obj
	$(LINK) /subsystem:efi_application /entry:efi_main /nodefaultlib /machine:x64 /dynamicbase /timestamp:0 /out:$@ build/trial-8265/clock.obj build/trial-8265/probe.obj build/trial-8265/qr.obj
# Standalone emulator fixture. Never included in all, the USB image, or a release.
HANDOFF_FLAGS := $(CFLAGS) -DVORAMNIA_FIRMWARE_DESKTOP -DVORAMNIA_TEST_IWL8265_HANDOFF -Isrc
build/handoff-fixture.img: tests/iwl8265_handoff_ovmf.c src/iwl8265_probe.c $(wildcard src/*.h) tools/mkimage.py
	mkdir -p build/handoff-fixture
	$(CC) $(HANDOFF_FLAGS) -c tests/iwl8265_handoff_ovmf.c -o build/handoff-fixture/main.obj
	$(CC) $(HANDOFF_FLAGS) -c src/iwl8265_probe.c -o build/handoff-fixture/probe.obj
	$(LINK) /subsystem:efi_application /entry:efi_main /nodefaultlib /machine:x64 /dynamicbase /timestamp:0 /out:build/handoff-fixture/BOOTX64.EFI build/handoff-fixture/main.obj build/handoff-fixture/probe.obj
	python3 tools/mkimage.py build/handoff-fixture/BOOTX64.EFI $@
build/%.obj: src/%.c $(wildcard src/*.h) build/.mode
	mkdir -p build/EFI/BOOT
	$(CC) $(CFLAGS) -c src/$*.c -o $@
build/%.obj: src/%.S
	mkdir -p build/EFI/BOOT
	$(CC) --target=x86_64-pc-windows-msvc -c $< -o $@
build/EFI/BOOT/BOOTX64.EFI: $(OBJECTS)
	$(LINK) /subsystem:efi_application /entry:efi_main /nodefaultlib /machine:x64 /dynamicbase /timestamp:0 /out:$@ $(OBJECTS)
build/voramnia.img: build/EFI/BOOT/BOOTX64.EFI tools/mkimage.py
	python3 tools/mkimage.py $< $@
CMD_HW_TEST_SOURCES := tests/test_iwl8265_cmd_hw.c src/iwl8265_survey_transport.c src/iwl8265_scan.c src/iwl8265_scan_rx.c src/iwl8265_calibration.c src/iwl8265_runtime_session.c src/iwl8265_paging.c src/iwl8265_init_session.c src/iwl8265_scan_board.c src/iwl8265_cmd_hw.c src/iwl8265_cmd_bus.c src/iwl8265_init_rx.c src/iwl8265_command.c src/iwl8265_nvm.c src/iwl8265_fw_profile.c src/iwl8265_upload.c src/iwl8265_fw.c src/update_manifest.c
HOST_TEST_CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined
build/test_iwl8265_cmd_hw: $(CMD_HW_TEST_SOURCES) $(wildcard src/*.h)
	mkdir -p build
	$(HOSTCC) $(HOST_TEST_CFLAGS) -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_RUNTIME_ONLY -DVORAMNIA_8265_SURVEY_LAB -Isrc $(CMD_HW_TEST_SOURCES) -o $@
ACTIVE_JOIN_TEST_SOURCES := tests/test_iwl8265_active_join.c src/iwl8265_join_transport.c src/iwl8265_command.c src/iwl8265_cmd_bus.c src/iwl8265_cmd_hw.c src/iwl8265_init_rx.c src/iwl8265_runtime_session.c src/iwl8265_survey_transport.c src/iwl8265_scan.c src/iwl8265_scan_rx.c src/iwl8265_calibration.c src/iwl8265_paging.c src/iwl8265_init_session.c src/iwl8265_scan_board.c src/iwl8265_nvm.c src/iwl8265_fw_profile.c src/iwl8265_upload.c src/iwl8265_fw.c src/update_manifest.c src/wifi_credentials.c src/wifi_crypto.c src/wifi_join.c src/wifi_dhcp.c src/wifi_dns.c src/wifi_net.c
build/test_iwl8265_active_join: $(ACTIVE_JOIN_TEST_SOURCES) $(wildcard src/*.h)
	mkdir -p build
	$(HOSTCC) $(HOST_TEST_CFLAGS) -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_RUNTIME_ONLY -DVORAMNIA_8265_SURVEY_LAB -DVORAMNIA_8265_JOIN_LAB -DVORAMNIA_8265_ACTIVE_JOIN_LAB -Isrc $(ACTIVE_JOIN_TEST_SOURCES) -o $@
MODEL_TEST_SOURCES := tests/test_iwl8265_model.c tests/iwl8265_model.c $(filter-out tests/test_iwl8265_active_join.c,$(ACTIVE_JOIN_TEST_SOURCES)) src/iwl8265_link.c src/iwl8265_fh_transport.c src/iwl8265_legacy_rx.c src/iwl8265_boot_core.c src/iwl8265_rx.c src/dmar_guard.c
build/test_iwl8265_model: $(MODEL_TEST_SOURCES) tests/iwl8265_model.h $(wildcard src/*.h)
	mkdir -p build
	$(HOSTCC) $(HOST_TEST_CFLAGS) -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_RUNTIME_ONLY -DVORAMNIA_8265_SURVEY_LAB -DVORAMNIA_8265_JOIN_LAB -DVORAMNIA_8265_ACTIVE_JOIN_LAB -Isrc -Itests $(MODEL_TEST_SOURCES) -o $@
FAILURE_PATH_TEST_SOURCES := tests/test_iwl8265_failure_paths.c $(filter-out tests/test_iwl8265_model.c,$(MODEL_TEST_SOURCES)) src/graphics.c src/native_init_trial.c src/report_qr.c src/wifi_update.c src/signed_update.c third_party/monocypher/src/monocypher.c third_party/monocypher/src/optional/monocypher-ed25519.c
build/test_iwl8265_failure_paths: $(FAILURE_PATH_TEST_SOURCES) tests/iwl8265_model.h $(wildcard src/*.h)
	mkdir -p build
	$(HOSTCC) -O2 -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections -DVORAMNIA_USB_TRIAL -DVORAMNIA_NATIVE_8265_LAB -DVORAMNIA_NATIVE_8265_TRIAL -DVORAMNIA_8265_DMA_PREFLIGHT -DVORAMNIA_8265_INIT_TRIAL -DVORAMNIA_8265_COMMAND_LAB -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_SURVEY_LAB -DVORAMNIA_8265_ROUTE_DETAIL_LAB -DVORAMNIA_8265_FIXED_SLOT_LAB -DVORAMNIA_8265_BRIDGE_IRQ_LAB -DVORAMNIA_8265_CONTINUE_LAB -DVORAMNIA_8265_JOIN_LAB -DVORAMNIA_8265_ACTIVE_JOIN_LAB -DVORAMNIA_8265_NET_UPDATE_LAB -DVORAMNIA_8265_PERSIST_UPDATE_LAB -Ithird_party/monocypher/src -Ithird_party/monocypher/src/optional -Isrc -Itests $(FAILURE_PATH_TEST_SOURCES) -o $@
build/test_iwl8265_active_join_screen: tests/test_iwl8265_join_screen.c src/graphics.c src/native_init_trial.c src/report_qr.c $(wildcard src/*.h)
	mkdir -p build
	cc -O2 -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections -DVORAMNIA_USB_TRIAL -DVORAMNIA_NATIVE_8265_LAB -DVORAMNIA_NATIVE_8265_TRIAL -DVORAMNIA_8265_DMA_PREFLIGHT -DVORAMNIA_8265_INIT_TRIAL -DVORAMNIA_8265_COMMAND_LAB -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_SURVEY_LAB -DVORAMNIA_8265_ROUTE_DETAIL_LAB -DVORAMNIA_8265_FIXED_SLOT_LAB -DVORAMNIA_8265_BRIDGE_IRQ_LAB -DVORAMNIA_8265_CONTINUE_LAB -DVORAMNIA_8265_JOIN_LAB -DVORAMNIA_8265_ACTIVE_JOIN_LAB -Isrc tests/test_iwl8265_join_screen.c src/graphics.c src/native_init_trial.c src/report_qr.c -o $@
build/test_iwl8265_net_update_screen: tests/test_iwl8265_join_screen.c src/graphics.c src/native_init_trial.c src/report_qr.c src/wifi_update.c src/wifi_net.c src/wifi_dns.c src/signed_update.c src/update_manifest.c third_party/monocypher/src/monocypher.c third_party/monocypher/src/optional/monocypher-ed25519.c $(wildcard src/*.h)
	mkdir -p build
	cc -O2 -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections -DVORAMNIA_USB_TRIAL -DVORAMNIA_NATIVE_8265_LAB -DVORAMNIA_NATIVE_8265_TRIAL -DVORAMNIA_8265_DMA_PREFLIGHT -DVORAMNIA_8265_INIT_TRIAL -DVORAMNIA_8265_COMMAND_LAB -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_SURVEY_LAB -DVORAMNIA_8265_ROUTE_DETAIL_LAB -DVORAMNIA_8265_FIXED_SLOT_LAB -DVORAMNIA_8265_BRIDGE_IRQ_LAB -DVORAMNIA_8265_CONTINUE_LAB -DVORAMNIA_8265_JOIN_LAB -DVORAMNIA_8265_ACTIVE_JOIN_LAB -DVORAMNIA_8265_NET_UPDATE_LAB -Ithird_party/monocypher/src -Ithird_party/monocypher/src/optional -Isrc tests/test_iwl8265_join_screen.c src/graphics.c src/native_init_trial.c src/report_qr.c src/wifi_update.c src/wifi_net.c src/wifi_dns.c src/signed_update.c src/update_manifest.c third_party/monocypher/src/monocypher.c third_party/monocypher/src/optional/monocypher-ed25519.c -o $@
build/test_uefi_signed_update: tests/test_uefi_signed_update.c src/uefi_signed_update.c src/signed_update.c src/persist_update.c src/native_update_store.c src/update_manifest.c src/wifi_update.c src/wifi_net.c src/wifi_dns.c third_party/monocypher/src/monocypher.c third_party/monocypher/src/optional/monocypher-ed25519.c $(wildcard src/*.h)
	mkdir -p build
	$(HOSTCC) $(HOST_TEST_CFLAGS) -Wno-misleading-indentation -fshort-wchar -DVORAMNIA_USB_TRIAL -DVORAMNIA_SIGNED_USB_UPDATE -DVORAMNIA_8265_INIT_TRIAL -DVORAMNIA_8265_JOIN_LAB -DVORAMNIA_8265_ACTIVE_JOIN_LAB -DVORAMNIA_8265_NET_UPDATE_LAB -DVORAMNIA_8265_PERSIST_UPDATE_LAB -DVORAMNIA_UPDATE_URL='"http://192.0.2.10:8080/voramnia/"' -Isrc -Ithird_party/monocypher/src -Ithird_party/monocypher/src/optional tests/test_uefi_signed_update.c src/uefi_signed_update.c src/signed_update.c src/persist_update.c src/native_update_store.c src/update_manifest.c src/wifi_update.c src/wifi_net.c src/wifi_dns.c third_party/monocypher/src/monocypher.c third_party/monocypher/src/optional/monocypher-ed25519.c -o $@
build/test_wifi_update: tests/test_wifi_update.c src/wifi_update.c src/wifi_net.c src/wifi_dns.c $(wildcard src/*.h)
	mkdir -p build
	$(HOSTCC) $(HOST_TEST_CFLAGS) -Isrc tests/test_wifi_update.c src/wifi_update.c src/wifi_net.c src/wifi_dns.c -o $@
build/wifi_update_host: tests/wifi_update_host.c src/wifi_update.c src/wifi_net.c src/wifi_dns.c src/signed_update.c src/persist_update.c src/update_manifest.c third_party/monocypher/src/monocypher.c third_party/monocypher/src/optional/monocypher-ed25519.c $(wildcard src/*.h)
	mkdir -p build
	$(HOSTCC) $(HOST_TEST_CFLAGS) -Isrc -Ithird_party/monocypher/src -Ithird_party/monocypher/src/optional tests/wifi_update_host.c src/wifi_update.c src/wifi_net.c src/wifi_dns.c src/signed_update.c src/persist_update.c src/update_manifest.c third_party/monocypher/src/monocypher.c third_party/monocypher/src/optional/monocypher-ed25519.c -o $@
build/test_usb_trial_menu: tests/test_usb_trial_menu.c src/usb_trial_menu.c $(wildcard src/*.h)
	mkdir -p build
	$(HOSTCC) $(HOST_TEST_CFLAGS) -fshort-wchar -DVORAMNIA_USB_TRIAL -DVORAMNIA_SIGNED_USB_UPDATE -DVORAMNIA_8265_NET_UPDATE_LAB -DVORAMNIA_8265_PERSIST_UPDATE_LAB -Isrc tests/test_usb_trial_menu.c src/usb_trial_menu.c -o $@
build/test_iwl8265_persist_update_screen: tests/test_iwl8265_join_screen.c src/graphics.c src/native_init_trial.c src/report_qr.c src/wifi_update.c src/wifi_net.c src/wifi_dns.c src/signed_update.c src/update_manifest.c third_party/monocypher/src/monocypher.c third_party/monocypher/src/optional/monocypher-ed25519.c $(wildcard src/*.h)
	mkdir -p build
	cc -O2 -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections -DVORAMNIA_USB_TRIAL -DVORAMNIA_NATIVE_8265_LAB -DVORAMNIA_NATIVE_8265_TRIAL -DVORAMNIA_8265_DMA_PREFLIGHT -DVORAMNIA_8265_INIT_TRIAL -DVORAMNIA_8265_COMMAND_LAB -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_SURVEY_LAB -DVORAMNIA_8265_ROUTE_DETAIL_LAB -DVORAMNIA_8265_FIXED_SLOT_LAB -DVORAMNIA_8265_BRIDGE_IRQ_LAB -DVORAMNIA_8265_CONTINUE_LAB -DVORAMNIA_8265_JOIN_LAB -DVORAMNIA_8265_ACTIVE_JOIN_LAB -DVORAMNIA_8265_NET_UPDATE_LAB -DVORAMNIA_8265_PERSIST_UPDATE_LAB -Ithird_party/monocypher/src -Ithird_party/monocypher/src/optional -Isrc tests/test_iwl8265_join_screen.c src/graphics.c src/native_init_trial.c src/report_qr.c src/wifi_update.c src/wifi_net.c src/wifi_dns.c src/signed_update.c src/update_manifest.c third_party/monocypher/src/monocypher.c third_party/monocypher/src/optional/monocypher-ed25519.c -o $@
build/test_persist_update_fat: tests/test_persist_update_fat.c tests/mtools_update_io.c tests/mtools_update_io.h src/persist_update.c src/update_manifest.c $(wildcard src/*.h)
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc -Itests tests/test_persist_update_fat.c tests/mtools_update_io.c src/persist_update.c src/update_manifest.c -o $@

test-persist-update-fat: build/test_persist_update_fat
	python3 tests/test_persist_update_fat.py
ifeq ($(NATIVE_8265_NET_UPDATE_LAB),1)
NET_UPDATE_TEST_DEPS := build/test_iwl8265_net_update_screen build/test_wifi_update build/wifi_update_host
NET_UPDATE_TEST_RUN := ./build/test_iwl8265_net_update_screen && ./build/test_wifi_update && python3 tests/test_wifi_update_http.py && python3 tests/test_omnivareth_update_server.py
else
NET_UPDATE_TEST_DEPS :=
NET_UPDATE_TEST_RUN :=
endif
ifeq ($(NATIVE_8265_PERSIST_UPDATE_LAB),1)
PERSIST_UPDATE_TEST_DEPS := build/test_usb_trial_menu build/test_iwl8265_persist_update_screen
PERSIST_UPDATE_TEST_RUN := ./build/test_usb_trial_menu && ./build/test_iwl8265_persist_update_screen
else
PERSIST_UPDATE_TEST_DEPS :=
PERSIST_UPDATE_TEST_RUN :=
endif
HOSTCC ?= cc
.PHONY: test-8265-init-session
test-8265-init-session: build/test_iwl8265_cmd_hw
	test -n "$(IWL8265_FIRMWARE)"
	./build/test_iwl8265_cmd_hw "$(IWL8265_FIRMWARE)"

test: all build/test_iwl8265_cmd_hw build/test_iwl8265_model build/test_iwl8265_failure_paths build/test_iwl8265_active_join_screen build/test_iwl8265_active_join build/test_uefi_signed_update $(NET_UPDATE_TEST_DEPS) $(PERSIST_UPDATE_TEST_DEPS)
	python3 tests/test_gate.py
	python3 tests/test_try_voramnia.py
	python3 tests/test_owner_vm.py
	python3 tests/test_signed_vm_update.py
	python3 tests/test_thinkpad_inventory.py
	python3 tests/test_voramnia_wifi_baseline.py
	python3 tests/test_thinkpad_usb.py
	python3 tests/test_thinkpad_trial4.py
	python3 tests/test_thinkpad_input_report.py
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_efi_desktop.c src/uefi_desktop.c src/desktop.c src/iwl8265_probe.c -o build/test_efi_desktop
	./build/test_efi_desktop
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -fshort-wchar -DVORAMNIA_FIRMWARE_DESKTOP -Isrc tests/test_firmware_pointer.c src/uefi_desktop.c src/desktop.c -o build/test_firmware_pointer
	./build/test_firmware_pointer
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -DVORAMNIA_FIRMWARE_DESKTOP -Isrc tests/test_iwl8265_clock.c src/iwl8265_probe.c -o build/test_iwl8265_clock
	./build/test_iwl8265_clock
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -DVORAMNIA_FIRMWARE_DESKTOP -DVORAMNIA_TEST_IWL8265_HANDOFF -Isrc tests/test_iwl8265_handoff.c src/iwl8265_probe.c -o build/test_iwl8265_handoff
	./build/test_iwl8265_handoff
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -DVORAMNIA_NATIVE_8265_LAB -Isrc tests/test_iwl8265_native.c src/iwl8265_native.c src/iwl8265_native_clock.c src/iwl8265_probe.c src/uefi_iwl8265_native.c src/vm.c -o build/test_iwl8265_native
	./build/test_iwl8265_native
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_pcie_aer_read.c src/pcie_aer_read.c -o build/test_pcie_aer_read
	./build/test_pcie_aer_read
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -DVORAMNIA_8265_INIT_TRIAL -Isrc tests/test_pcie_ecam.c src/pcie_ecam.c src/pcie_aer_read.c src/acpi.c src/vm.c -o build/test_pcie_ecam
	./build/test_pcie_ecam
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_iwl8265_route.c src/iwl8265_route.c src/pcie_ecam.c src/vm.c -o build/test_iwl8265_route
	./build/test_iwl8265_route
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -DVORAMNIA_8265_FIXED_SLOT_LAB -Isrc tests/test_iwl8265_route.c src/iwl8265_route.c src/pcie_ecam.c src/vm.c -o build/test_iwl8265_fixed_slot
	./build/test_iwl8265_fixed_slot
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -DVORAMNIA_8265_FIXED_SLOT_LAB -DVORAMNIA_8265_BRIDGE_IRQ_LAB -Isrc tests/test_iwl8265_route.c src/iwl8265_route.c src/pcie_ecam.c src/vm.c -o build/test_iwl8265_bridge_irq
	./build/test_iwl8265_bridge_irq
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_native_wifi_time.c src/native_wifi_time.c -o build/test_native_wifi_time
	./build/test_native_wifi_time
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -DVORAMNIA_FIRMWARE_DESKTOP -Isrc tests/test_firmware_composite.c src/graphics.c src/desktop.c src/report_qr.c -o build/test_firmware_composite
	./build/test_firmware_composite
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_iwl8265_fw.c src/iwl8265_fw.c -o build/test_iwl8265_fw
	./build/test_iwl8265_fw
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_iwl8265_upload.c src/iwl8265_upload.c src/iwl8265_fw.c src/update_manifest.c -o build/test_iwl8265_upload
	./build/test_iwl8265_upload
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_iwl8265_nvm.c src/iwl8265_nvm.c src/iwl8265_fw_profile.c src/iwl8265_upload.c src/iwl8265_fw.c src/update_manifest.c -o build/test_iwl8265_nvm
	./build/test_iwl8265_nvm
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_iwl8265_command.c src/iwl8265_command.c src/iwl8265_nvm.c src/iwl8265_fw_profile.c src/iwl8265_upload.c src/iwl8265_fw.c src/update_manifest.c -o build/test_iwl8265_command
	./build/test_iwl8265_command
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_iwl8265_init_rx.c src/iwl8265_init_rx.c src/iwl8265_command.c src/iwl8265_nvm.c src/iwl8265_fw_profile.c src/iwl8265_upload.c src/iwl8265_fw.c src/update_manifest.c -o build/test_iwl8265_init_rx
	./build/test_iwl8265_init_rx
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_iwl8265_scan.c src/iwl8265_scan_rx.c src/iwl8265_scan.c src/iwl8265_scan_board.c src/iwl8265_nvm.c src/iwl8265_fw_profile.c src/iwl8265_upload.c src/iwl8265_fw.c src/update_manifest.c -o build/test_iwl8265_scan
	./build/test_iwl8265_scan
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_iwl8265_calibration.c src/iwl8265_calibration.c src/iwl8265_paging.c src/iwl8265_scan.c src/iwl8265_scan_board.c src/iwl8265_fw_profile.c src/iwl8265_upload.c src/iwl8265_fw.c src/update_manifest.c -o build/test_iwl8265_calibration
	./build/test_iwl8265_calibration
	./build/test_iwl8265_cmd_hw
	cc -O2 -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections -DVORAMNIA_USB_TRIAL -DVORAMNIA_NATIVE_8265_LAB -DVORAMNIA_NATIVE_8265_TRIAL -DVORAMNIA_8265_DMA_PREFLIGHT -DVORAMNIA_8265_INIT_TRIAL -DVORAMNIA_8265_COMMAND_LAB -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_SURVEY_LAB -Isrc tests/test_iwl8265_survey_screen.c src/graphics.c src/native_init_trial.c src/report_qr.c -o build/test_iwl8265_survey_screen
	./build/test_iwl8265_survey_screen build/survey-preview.ppm
	cc -O2 -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections -DVORAMNIA_USB_TRIAL -DVORAMNIA_NATIVE_8265_LAB -DVORAMNIA_NATIVE_8265_TRIAL -DVORAMNIA_8265_DMA_PREFLIGHT -DVORAMNIA_8265_INIT_TRIAL -DVORAMNIA_8265_COMMAND_LAB -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_SURVEY_LAB -DVORAMNIA_8265_ROUTE_DETAIL_LAB -Isrc tests/test_iwl8265_survey_screen.c src/graphics.c src/native_init_trial.c src/report_qr.c -o build/test_iwl8265_route_screen
	./build/test_iwl8265_route_screen
	cc -O2 -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections -DVORAMNIA_USB_TRIAL -DVORAMNIA_NATIVE_8265_LAB -DVORAMNIA_NATIVE_8265_TRIAL -DVORAMNIA_8265_DMA_PREFLIGHT -DVORAMNIA_8265_INIT_TRIAL -DVORAMNIA_8265_COMMAND_LAB -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_SURVEY_LAB -DVORAMNIA_8265_ROUTE_DETAIL_LAB -DVORAMNIA_8265_FIXED_SLOT_LAB -Isrc tests/test_iwl8265_survey_screen.c src/graphics.c src/native_init_trial.c src/report_qr.c -o build/test_iwl8265_slot_screen
	./build/test_iwl8265_slot_screen
	cc -O2 -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections -DVORAMNIA_USB_TRIAL -DVORAMNIA_NATIVE_8265_LAB -DVORAMNIA_NATIVE_8265_TRIAL -DVORAMNIA_8265_DMA_PREFLIGHT -DVORAMNIA_8265_INIT_TRIAL -DVORAMNIA_8265_COMMAND_LAB -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_SURVEY_LAB -DVORAMNIA_8265_ROUTE_DETAIL_LAB -DVORAMNIA_8265_FIXED_SLOT_LAB -DVORAMNIA_8265_BRIDGE_IRQ_LAB -Isrc tests/test_iwl8265_survey_screen.c src/graphics.c src/native_init_trial.c src/report_qr.c -o build/test_iwl8265_irq_screen
	./build/test_iwl8265_irq_screen
	cc -O2 -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections -DVORAMNIA_USB_TRIAL -DVORAMNIA_NATIVE_8265_LAB -DVORAMNIA_NATIVE_8265_TRIAL -DVORAMNIA_8265_DMA_PREFLIGHT -DVORAMNIA_8265_INIT_TRIAL -DVORAMNIA_8265_COMMAND_LAB -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_SURVEY_LAB -DVORAMNIA_8265_ROUTE_DETAIL_LAB -DVORAMNIA_8265_FIXED_SLOT_LAB -DVORAMNIA_8265_BRIDGE_IRQ_LAB -DVORAMNIA_8265_CONTINUE_LAB -Isrc tests/test_iwl8265_survey_screen.c src/graphics.c src/native_init_trial.c src/report_qr.c -o build/test_iwl8265_continue_screen
	./build/test_iwl8265_continue_screen
	cc -O2 -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections -DVORAMNIA_USB_TRIAL -DVORAMNIA_NATIVE_8265_LAB -DVORAMNIA_NATIVE_8265_TRIAL -DVORAMNIA_8265_DMA_PREFLIGHT -DVORAMNIA_8265_INIT_TRIAL -DVORAMNIA_8265_COMMAND_LAB -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -DVORAMNIA_8265_SURVEY_LAB -DVORAMNIA_8265_ROUTE_DETAIL_LAB -DVORAMNIA_8265_FIXED_SLOT_LAB -DVORAMNIA_8265_BRIDGE_IRQ_LAB -DVORAMNIA_8265_CONTINUE_LAB -DVORAMNIA_8265_JOIN_LAB -Isrc tests/test_iwl8265_join_screen.c src/graphics.c src/native_init_trial.c src/report_qr.c -o build/test_iwl8265_join_screen
	./build/test_iwl8265_join_screen build/join-preview.ppm
	./build/test_iwl8265_active_join_screen
	./build/test_iwl8265_active_join
	./build/test_iwl8265_model
	./build/test_iwl8265_failure_paths
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_wifi_credentials.c src/wifi_credentials.c src/wifi_crypto.c -o build/test_wifi_credentials
	./build/test_wifi_credentials
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_wifi_join_offline.c src/wifi_crypto.c src/wifi_credentials.c src/wifi_join.c src/wifi_dhcp.c src/wifi_dns.c src/wifi_net.c -o build/test_wifi_join_offline
	./build/test_wifi_join_offline
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -DVORAMNIA_8265_JOIN_LAB -Isrc tests/test_iwl8265_join_scan.c src/iwl8265_scan.c src/iwl8265_scan_rx.c src/iwl8265_scan_board.c src/iwl8265_nvm.c src/iwl8265_fw_profile.c src/iwl8265_upload.c src/iwl8265_fw.c src/update_manifest.c -o build/test_iwl8265_join_scan
	./build/test_iwl8265_join_scan
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -DVORAMNIA_8265_COMMAND_LAB -DVORAMNIA_8265_CAL_LAB -DVORAMNIA_8265_RUNTIME_LAB -Isrc tests/test_iwl8265_native_cmd.c src/iwl8265_native_dma.c src/dmar_guard.c src/memory.c -o build/test_iwl8265_native_cmd
	./build/test_iwl8265_native_cmd
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_iwl8265_rx.c src/iwl8265_rx.c src/iwl8265_upload.c src/iwl8265_fw.c src/update_manifest.c -o build/test_iwl8265_rx
	./build/test_iwl8265_rx
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_uefi_pci_dma.c src/uefi_pci_dma.c -o build/test_uefi_pci_dma
	./build/test_uefi_pci_dma
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_iwl8265_boot.c src/iwl8265_boot.c src/iwl8265_boot_core.c src/iwl8265_native_dma.c src/iwl8265_legacy_rx.c src/dmar_guard.c src/memory.c src/iwl8265_rx.c src/iwl8265_upload.c src/iwl8265_fw.c src/uefi_pci_dma.c src/update_manifest.c -o build/test_iwl8265_boot
	./build/test_iwl8265_boot
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_dmar_guard.c src/dmar_guard.c -o build/test_dmar_guard
	./build/test_dmar_guard
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -DVORAMNIA_NATIVE_8265_LAB -DVORAMNIA_8265_DMA_PREFLIGHT -Isrc tests/test_iwl8265_native_platform.c src/iwl8265_native_platform.c src/iwl8265_native.c src/vm.c -o build/test_iwl8265_native_platform
	./build/test_iwl8265_native_platform
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_iwl8265_legacy_rx.c src/iwl8265_legacy_rx.c -o build/test_iwl8265_legacy_rx
	./build/test_iwl8265_legacy_rx
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_iwl8265_fh_transport.c src/iwl8265_fh_transport.c src/iwl8265_legacy_rx.c src/iwl8265_upload.c src/iwl8265_fw.c src/update_manifest.c -o build/test_iwl8265_fh_transport
	./build/test_iwl8265_fh_transport
	cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_iwl8265_link.c src/iwl8265_link.c src/iwl8265_fw_profile.c src/iwl8265_boot_core.c src/iwl8265_fh_transport.c src/iwl8265_legacy_rx.c src/iwl8265_rx.c src/iwl8265_upload.c src/iwl8265_fw.c src/update_manifest.c -o build/test_iwl8265_link
	./build/test_iwl8265_link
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
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc -Ithird_party/monocypher/src -Ithird_party/monocypher/src/optional tests/test_signed_update.c src/signed_update.c src/update_manifest.c third_party/monocypher/src/monocypher.c third_party/monocypher/src/optional/monocypher-ed25519.c -o build/test_signed_update
	./build/test_signed_update
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_persist_update.c src/persist_update.c src/update_manifest.c -o build/test_persist_update
	./build/test_persist_update
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_persist_update_faults.c src/persist_update.c src/update_manifest.c -o build/test_persist_update_faults
	./build/test_persist_update_faults
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -DVORAMNIA_TEST_REPORT_LIMITS -Isrc tests/test_persist_update_process.c tests/disk_update_io.c src/persist_update.c src/update_manifest.c -o build/test_persist_update_process
	./build/test_persist_update_process
	./build/test_uefi_signed_update
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc -Ithird_party/monocypher/src -Ithird_party/monocypher/src/optional tests/signed_update_host.c src/signed_update.c src/update_manifest.c third_party/monocypher/src/monocypher.c third_party/monocypher/src/optional/monocypher-ed25519.c -o build/signed_update_host
	python3 tests/test_signed_update_install.py
	python3 tests/test_image.py build/voramnia.img build/EFI/BOOT/BOOTX64.EFI
	$(if $(NET_UPDATE_TEST_RUN),$(NET_UPDATE_TEST_RUN))
	$(if $(PERSIST_UPDATE_TEST_RUN),$(PERSIST_UPDATE_TEST_RUN))
clean:
	rm -rf build
boot-test: all
	python3 tests/test_gate.py
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_state.c src/state.c src/desktop.c -o build/test_state
	./build/test_state
	cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/test_reclaim.c src/memory.c -o build/test_reclaim
	./build/test_reclaim
	python3 tools/boot_smoke.py
