#!/usr/bin/env python3
"""Read and validate the offline Wi-Fi diagnostics QR from a local image."""
import argparse
import json
import re

from PIL import Image
import zxingcpp


PATTERN = re.compile(r"VORA-WIFI1 T=(\d{2}) R=(\d{2}) N=(\d{2}) O=(\d{2}) "
                     r"D=(\d{2}) C=(\d{2}) X=(\d{2}) P=(\d{2}) S=(\d{2})")
HANDOFF_PATTERN = re.compile(r"VORA-WIFI2 T=11 H=(0[012]) R=([0-9]{2})")
HANDOFF = ("NOT RELEASED", "RELEASE VERIFIED", "RESTART REQUIRED")
NATIVE_PATTERN = re.compile(r"VORA-WIFI3 T=12 P=([0-9]{2}) R=([0-9]{2}) D=(0[012])")
NATIVE = ("NOT RUN", "CARD NOT FOUND", "AMBIGUOUS PCI", "NO FIRMWARE BAR EVIDENCE",
          "IDENTITY CHANGED", "BAR CHANGED", "ACTIVE PCI", "UNKNOWN CAPABILITIES",
          "NOT IN D0", "NO SAFE CONTROL PAGE", "CONFIG CHECK PASSED", "NO PCI CONFIG ACCESS")
TIMER = ("NOT USED", "ACPI PM", "CPU REFERENCE")
DMA_PATTERN = re.compile(r"VORA-DMA1 T=13 P=([0-9]{2}) D=(0[01234]) N=(0[0-8]) B=(0[01])")
DMA_MODE = ("UNKNOWN", "TRANSLATION INACTIVE", "PROTECTION ACTIVE", "PROTECTION REQUIRED", "SCOPE NOT PROVED")
INIT_PATTERN = re.compile(r"VORA-INIT1 T=14 P=([0-9]{2}) D=(0[0-4]) "
                          r"L=([0-9]{2}) A=([0-9]{2}) R=(0[0-2]) C=([0-9]{2})")
INIT_TRACE_PATTERN = re.compile(r"VORA-INIT2 T=15 P=([0-9]{2}) D=(0[0-4]) "
                                r"L=([0-9]{2}) A=([0-9]{2}) R=(0[0-2]) C=([0-9]{2}) "
                                r"X=([0-9]{2}) F=([0-9]{2})")
INIT_FAULT_PATTERN = re.compile(INIT_TRACE_PATTERN.pattern.replace("INIT2 T=15", "INIT3 T=16")
                                + r" E=([0-9A-F]{2})")
INIT_HOST_PATTERN = re.compile(INIT_FAULT_PATTERN.pattern.replace("INIT3 T=16", "INIT4 T=17")
                               + r" H=([0-9A-F]{2})")
INIT_PHASE_PATTERN = re.compile(INIT_HOST_PATTERN.pattern.replace("INIT4 T=17", "INIT5 T=18")
                                + r" J=([0-9A-F]{8})")
INIT_CONTAIN_PATTERN = re.compile(INIT_PHASE_PATTERN.pattern.replace("INIT5 T=18", "INIT6 T=19")
                                  + r"([012])")
INIT_RX20_PATTERN = re.compile(INIT_CONTAIN_PATTERN.pattern.replace("T=19", "T=20"))
INIT_ROUTE_PATTERN = re.compile(INIT_RX20_PATTERN.pattern.replace("T=20", "T=21") + r"([0-5])")
INIT_PROFILE_PATTERN = re.compile(INIT_ROUTE_PATTERN.pattern.replace("T=21", "T=22"))
INIT_STARTUP_PATTERN = re.compile(INIT_PROFILE_PATTERN.pattern.replace("T=22", "T=24"))
INIT_DEADLINE_PATTERN = re.compile(INIT_STARTUP_PATTERN.pattern.replace("T=24", "T=25"))
INIT_COMMAND_PATTERN = re.compile(INIT_DEADLINE_PATTERN.pattern.replace("T=25", "T=31"))
INIT_CAL_PATTERN = re.compile(INIT_COMMAND_PATTERN.pattern.replace("T=31", "T=32"))
COMMAND_RESULTS = ("BOARD SETTINGS VERIFIED", "COMMAND FAILED", "COMMAND TIMEOUT", "BOARD DATA INVALID")
CAL_RESULTS = ("INIT CALIBRATION VERIFIED", "CALIBRATION FAILED", "CALIBRATION TIMEOUT")
INIT_RUNTIME_PATTERN = re.compile(INIT_CAL_PATTERN.pattern.replace("T=32", "T=33"))
RUNTIME_RESULTS = ("REGULAR FIRMWARE VERIFIED", "REGULAR COMMAND TIMEOUT", "REGULAR FIRMWARE NO REPLY", "REGULAR FIRMWARE FAILED")
INIT_SURVEY_PATTERN = re.compile(INIT_RUNTIME_PATTERN.pattern.replace("T=33", "T=34"))
INIT_ROUTE_DETAIL_PATTERN = re.compile(INIT_SURVEY_PATTERN.pattern.replace("T=34", "T=35"))
INIT_FIXED_SLOT_PATTERN = re.compile(INIT_ROUTE_DETAIL_PATTERN.pattern.replace("T=35", "T=36"))
INIT_BRIDGE_IRQ_PATTERN = re.compile(INIT_FIXED_SLOT_PATTERN.pattern.replace("T=36", "T=37"))
INIT_RX_POINTER_PATTERN = re.compile(INIT_BRIDGE_IRQ_PATTERN.pattern.replace("T=37", "T=38"))
INIT_CONTINUE_PATTERN = re.compile(INIT_RX_POINTER_PATTERN.pattern.replace("T=38", "T=39"))
ROUTE_DETAILS = ("NOT REPORTED", "UPSTREAM TOPOLOGY UNKNOWN", "UNSUPPORTED ROOT PORT", "PCI CONFIG READ FAILED",
                 "BRIDGE MEMORY DECODE OFF", "CARD BUS MASTER ALREADY ON", "PCI IDENTITY CHANGED",
                 "ROOT CAPABILITY INVALID", "ROOT PORT NOT IN D0", "ROOT MSI ENABLED", "ROOT MSI-X ENABLED",
                 "ROOT SLOT CONTROL PRESENT", "ROOT EVENTS ENABLED", "PCIE LINK NOT READY",
                 "LEGACY INTERRUPT NOT MASKED", "SHARED BRIDGE BUS RANGE", "ANOTHER DEVICE ON THIS BUS",
                 "ROOT POWER CAPABILITY MISSING", "SLOT SUPPORTS HOT PLUG", "SLOT POWER OR LATCH HARDWARE",
                 "SLOT CONTROLS STILL ACTIVE", "SLOT STATUS NOT SAFE", "LEGACY INTERRUPT ALREADY PENDING",
                 "CARD INTERRUPT NOT MASKED", "BRIDGE INTERRUPT STATE NOT SAFE")
SURVEY_RESULTS = ("PASSIVE SURVEY COMPLETE", "SURVEY REJECTED", "SURVEY TIMEOUT")
ROUTES = ("NOT CHECKED", "ALREADY FORWARDING", "ENABLED VERIFIED FORWARDING",
          "ROUTE REFUSED", "ROUTE CHANGED", "ROUTE RESTORE UNCERTAIN")
AER_CLASSES = ("LINK OR REPLAY", "COMPLETION TIMEOUT", "COMPLETER ABORT", "BAD PACKET",
               "REQUEST REJECTED", "INTERNAL ERROR", "OTHER")
SUMMARY_CLASSES = ("PCIE CORRECTABLE", "PCIE NONFATAL", "PCIE FATAL", "PCIE UNSUPPORTED REQUEST",
                   "LEGACY PCI ERROR")
HOST_FAULTS = ("ENDPOINT STATUS SAMPLED", "PCI PARITY", "PCI ABORT", "PCI SYSTEM ERROR",
               "PCIE CORRECTABLE", "PCIE NONFATAL", "PCIE FATAL", "PCIE UNSUPPORTED REQUEST")
FAULTS = ("DMA HARDWARE ERROR", "MICROCODE ERROR", "THERMAL RADIO STOP", "FLOW HANDLER ERROR",
          "TX DETAIL AVAILABLE", "INTERNAL MEMORY ADDRESS ERROR", "HOST DWORD COUNT ERROR",
          "OTHER TX CHANNEL ERROR")
TRANSFER = ("NONE", "PLAN", "MAC LEASE", "UNEXPECTED TX QUEUE", "STALE COMPLETION",
            "SRAM BANK CHECK", "BUFFER CHECK", "DESCRIPTOR WRITE", "MAC RELEASE", "DEVICE ERROR",
            "NO NEW TX SUMMARY", "TIMER FAILURE", "ACK LEASE", "ACK CLEAR", "SRAM RESTORE",
            "ACK LEASE RELEASE", "CHUNK ACKNOWLEDGED", "CPU SECTION MARKER")
INIT_STAGES = ("NONE", "PCI", "CSR", "OWNERSHIP", "RESET", "CLOCK", "MAC ACCESS",
               "RF SWITCH", "QUIET QUEUES", "LIVE DMA POLICY", "BME", "RX SETUP",
               "FIRMWARE TRANSFER", "WAIT ALIVE", "SKU SETUP", "FIRMWARE MAILBOX", "KEEP WARM DMA PAGE", "FIRMWARE CPU RELEASE", "RX POINTERS / BME OFF", "UPSTREAM PCIE ROUTE", "FIRMWARE PROFILE", "TX SCHEDULER GATE",
               "INIT BOARD COMMANDS", "INIT RADIO CALIBRATION", "REGULAR FIRMWARE", "PASSIVE WI-FI SURVEY")
INIT_RESULTS = ("NOT RUN", "FIRMWARE REJECTED", "NOT OWNED", "NO DMA", "START FAILED",
                "TRANSFER FAILED", "ALIVE TIMEOUT", "BAD RX", "FIRMWARE ERROR",
                "ALIVE RF BLOCKED", "ALIVE CONFIRMED", "SHUTDOWN UNCERTAIN")
RESULTS = ("NOT RUN", "CLOCK READY", "CLOCK TIMEOUT", "CARD NOT FOUND",
           "MATCH AMBIGUOUS", "BAR UNAVAILABLE", "ACCESS FAILED", "RESTART NEEDED",
           "TEST UNAVAILABLE", "FIRMWARE OWNER", "DMA ENABLED", "MAC BUSY",
           "CLAIM REFUSED", "EFI WLAN ACTIVE", "OWNER UNKNOWN")


def decode(path):
    with Image.open(path) as frame:
        code = zxingcpp.read_barcode(frame, formats=zxingcpp.BarcodeFormat.QRCode)
    if not code:
        raise ValueError("No supported offline Wi-Fi report in the image")
    return decode_text(code.text)


def decode_text(payload):
    deadline_trace = INIT_DEADLINE_PATTERN.fullmatch(payload)
    continue_trace = INIT_CONTINUE_PATTERN.fullmatch(payload)
    rx_pointer_trace = continue_trace or INIT_RX_POINTER_PATTERN.fullmatch(payload)
    bridge_irq_trace = continue_trace or rx_pointer_trace or INIT_BRIDGE_IRQ_PATTERN.fullmatch(payload)
    fixed_slot_trace = bridge_irq_trace or INIT_FIXED_SLOT_PATTERN.fullmatch(payload)
    detail_trace = fixed_slot_trace or INIT_ROUTE_DETAIL_PATTERN.fullmatch(payload)
    survey_trace = detail_trace or INIT_SURVEY_PATTERN.fullmatch(payload)
    runtime_trace = survey_trace or INIT_RUNTIME_PATTERN.fullmatch(payload)
    cal_trace = runtime_trace or INIT_CAL_PATTERN.fullmatch(payload)
    command_trace = cal_trace or INIT_COMMAND_PATTERN.fullmatch(payload)
    startup_trace = command_trace or deadline_trace or INIT_STARTUP_PATTERN.fullmatch(payload)
    profile_trace = startup_trace or INIT_PROFILE_PATTERN.fullmatch(payload)
    route_trace = profile_trace or INIT_ROUTE_PATTERN.fullmatch(payload)
    rx20_trace = route_trace or INIT_RX20_PATTERN.fullmatch(payload)
    contain_trace = rx20_trace or INIT_CONTAIN_PATTERN.fullmatch(payload)
    phase_trace = contain_trace or INIT_PHASE_PATTERN.fullmatch(payload)
    host_trace = phase_trace or INIT_HOST_PATTERN.fullmatch(payload)
    fault_trace = host_trace or INIT_FAULT_PATTERN.fullmatch(payload)
    trace = fault_trace or INIT_TRACE_PATTERN.fullmatch(payload)
    if match := trace or INIT_PATTERN.fullmatch(payload):
        group = match.groups()
        route = int(group[-1]) if route_trace else 0
        group = group[:-1] if route_trace else group
        containment = int(group[-1]) if contain_trace else 0
        group = group[:-1] if contain_trace else group
        phase_hex = group[-1] if phase_trace else None
        group = group[:-1] if phase_trace else group
        host = int(group[-1], 16) if host_trace else 0
        group = group[:-1] if host_trace else group
        fault = int(group[-1], 16) if fault_trace else 0
        pci, dma, stage, result, timer, chunks, *more = map(int, group[:-1] if fault_trace else group)
        if continue_trace:
            stage_result_bad = (
                (result in (6, 7, 8, 9, 10) and (stage, chunks) != (13, 11))
                or (result in (12, 13, 14, 15) and (stage, chunks) != (22, 11))
                or (result in (16, 17, 18) and (stage, chunks) != (23, 11))
                or (result in (19, 20, 22) and (stage, chunks) != (24, 10))
                or (result == 21 and (stage, chunks) != (13, 10))
                or (result in (23, 24, 25) and (stage, chunks) != (25, 10)))
            chunked_stages = (12, 13, 22, 23, 24, 25)
        else:
            stage_result_bad = (
                (result in (6, 7, 8, 9, 10, 12, 13, 14, 15, 16, 17, 18) and (stage, chunks) != (13, 11))
                or (result in (19, 20, 21, 22, 23, 24, 25) and (stage, chunks) != (13, 10)))
            chunked_stages = (12, 13)
        if (not 0 < pci < len(NATIVE) or stage >= len(INIT_STAGES) - (0 if continue_trace else 4) - (0 if startup_trace else 1 if profile_trace else 2 if route_trace else 3 if rx20_trace else 4 if contain_trace else 5 if host_trace else 6 if fault_trace else 8)
                or result >= len(INIT_RESULTS) + (len(COMMAND_RESULTS) if command_trace else 0) + (len(CAL_RESULTS) if cal_trace else 0)
                             + (len(RUNTIME_RESULTS) if runtime_trace else 0) + (len(SURVEY_RESULTS) if survey_trace else 0) or chunks > 11
                or (result and (pci != 10 or dma != 1 or not timer))
                or (not result and (stage or timer or chunks))
                or (chunks and stage not in chunked_stages)
                or stage_result_bad):
            raise ValueError("Inconsistent Trial 14 INIT report")
        info = {"trial": 39 if continue_trace else 38 if rx_pointer_trace else 37 if bridge_irq_trace else 36 if fixed_slot_trace else 35 if detail_trace else 34 if survey_trace else 33 if runtime_trace else 32 if cal_trace else 31 if command_trace else 25 if deadline_trace else 24 if startup_trace else 22 if profile_trace else 21 if route_trace else 20 if rx20_trace else 19 if contain_trace else 18 if phase_trace else 17 if host_trace else 16 if fault_trace else 15 if trace else 14, "pci": NATIVE[pci], "dma": DMA_MODE[dma],
                "stage": INIT_STAGES[stage], "result": (INIT_RESULTS + COMMAND_RESULTS + CAL_RESULTS + RUNTIME_RESULTS + SURVEY_RESULTS)[result],
                "timer": TIMER[timer], "chunks": chunks, "raw_report": payload}
        if trace:
            sub, flags = more
            if detail_trace and stage == 19 and route == 3:
                max_reason = 24 if bridge_irq_trace else 21 if fixed_slot_trace else 17
                if not 0 < sub <= max_reason or flags or result not in (4, 11) or chunks:
                    raise ValueError("Inconsistent route rejection report")
                info["upstream_rejection"] = ROUTE_DETAILS[sub]
                sub = 0
            sub_stages = (12, 13, 22, 23, 24, 25) if continue_trace else (12, 13)
            if (sub >= len(TRANSFER) or flags > 15 or ((sub or flags) and stage not in sub_stages)
                    or (flags & 14 and not flags & 1)
                    or (result in (6, 7, 8, 9, 10, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25) and (sub != 17 or flags & 3 != 3))):
                raise ValueError("Inconsistent Trial 15 transfer trace")
            info.update(transfer=TRANSFER[sub], doorbell_written=bool(flags & 1),
                        new_csr_summary=bool(flags & 2), raw_fh_bit_seen=bool(flags & 4),
                        error_bit_seen=bool(flags & 8))
        if fault_trace:
            if ((fault & 0xf0 and not fault & 9) or (fault & 0xe0 and not fault & 16)
                    or (fault & 16 and fault & 4) or (fault and result not in (4, 5, 11))
                    or (flags & 8 and not fault)):
                raise ValueError("Inconsistent Trial 16 fault detail")
            info["faults"] = [label for i, label in enumerate(FAULTS) if fault & (1 << i)]
        if host_trace:
            if host and (not host & 1 or stage != 12 or result not in (5, 11)):
                raise ValueError("Inconsistent Trial 17 endpoint details")
            info["endpoint_status_sampled"] = bool(host & 1)
            info["fresh_endpoint_faults"] = [
                label for i, label in enumerate(HOST_FAULTS[1:], start=1) if host & (1 << i)]
        if phase_hex is not None:
            observations = bytes.fromhex(phase_hex)
            labels = ("adapter_setup", "adapter_transfer", "upstream_setup", "upstream_transfer")
            for index, (label, obs) in enumerate(zip(labels, observations)):
                if obs and (result not in (4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25) or
                            (index % 2 and stage not in (12, 13))):
                    raise ValueError("Inconsistent Lab 18 phase detail")
                if not obs:
                    info[label] = None
                elif obs & 128:
                    info[label] = {"source": "AER", "new": [
                        name for n, name in enumerate(AER_CLASSES) if obs & (1 << n)]}
                elif index < 2 and 64 <= obs <= 95:
                    info[label] = {"source": "ENDPOINT STATUS", "new": [
                        name for n, name in enumerate(SUMMARY_CLASSES) if obs & (1 << n)]}
                else:
                    raise ValueError("Invalid Lab 18 phase observation")
        if contain_trace:
            if containment and result != 11:
                raise ValueError("Inconsistent Lab 19 containment result")
            info["containment"] = ("NOT USED", "PCI BME OFF, MEMORY QUARANTINED",
                                   "PCI BME NOT VERIFIED, MEMORY QUARANTINED")[containment]
        if route_trace:
            if (route and result not in (4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25)) or (route == 5 and result != 11):
                raise ValueError("Inconsistent Lab 21 route observation")
            info["upstream_forwarding"] = ROUTES[route]
        return info
    if match := DMA_PATTERN.fullmatch(payload):
        pci, dma, units, bar = map(int, match.groups())
        if not 0 < pci < len(NATIVE) or (bar and pci != 10) or (dma and not units):
            raise ValueError("Inconsistent Trial 13 DMA preflight")
        return {"trial":13, "pci":NATIVE[pci], "dma":DMA_MODE[dma],
                "remapping_units":units, "full_bar_window":bool(bar), "raw_report":payload}
    if match := NATIVE_PATTERN.fullmatch(payload):
        pre, result, timer = map(int, match.groups())
        if not (0 < pre < len(NATIVE) and 0 <= result < len(RESULTS)):
            raise ValueError("Unsupported Trial 12 native result")
        if ((pre not in (9, 10) and (result or timer))
                or (pre == 9 and (result, bool(timer)) not in ((0, False), (5, True)))
                or (pre == 10 and (not result or (not timer and result != 8)))):
            raise ValueError("Inconsistent Trial 12 preflight, clock or timer result")
        return {"trial":12, "preflight":NATIVE[pre], "clock":RESULTS[result],
                "timer":TIMER[timer], "raw_report":payload}
    if match := HANDOFF_PATTERN.fullmatch(payload):
        handoff, result = map(int, match.groups())
        if (not 0 < result < len(RESULTS) or (handoff == 2 and result != 7)
                or (handoff == 0 and result not in (3, 4, 8, 9))):
            raise ValueError("Unsupported Trial 11 handoff result")
        return {"trial": 11, "handoff": HANDOFF[handoff], "result": RESULTS[result],
                "raw_report": payload}
    if not (match := PATTERN.fullmatch(payload)):
        raise ValueError("No supported offline Wi-Fi report in the image")
    trial, result, matches, known, drivers, children, exclusive, pci, svc = map(int, match.groups())
    if not (trial == 10 and 0 < result < len(RESULTS) and known < 2 and pci < 8 and svc < 8):
        raise ValueError("Unsupported Wi-Fi report values")
    return {"trial": trial, "result": RESULTS[result], "matching_cards": matches,
            "ownership_list_known": bool(known), "driver_entries": drivers, "child_entries": children,
            "exclusive_entries": exclusive, "pci_command_readable": bool(pci & 1),
            "memory_decode": bool(pci & 2) if pci & 1 else None,
            "bus_master_enabled": bool(pci & 4) if pci & 1 else None,
            "controller_linked_wifi": bool(svc & 1), "controller_linked_wifi2": bool(svc & 2),
            "controller_linked_snp": bool(svc & 4), "raw_report": payload}


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("image")
    print(json.dumps(decode(cli.parse_args().image), indent=2))
