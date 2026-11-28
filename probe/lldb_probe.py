"""lldb commands for the Darwin probe.

Loads Studio stopped at its entry, works out the ASLR slide from the main
image, then places automatically continuing breakpoints at the three addresses
that matter.  Each hit prints the registers, so the log can be compared with
the Android port at the same virtual addresses.

Usage in the workflow:

    lldb -b -o "command script import probe/lldb_probe.py" \
           -o "probe_start()" BIN
"""
import lldb

TEXT_VMADDR = 0x100000000
SLIDE = 0
SITES = [
    (0x102702754, "sysconf_call"),
    (0x102702780, "mmap_call"),
    (0x10000d478, "bitset_walk"),
    (0x10000d4d8, "bitset_load"),
]
LABELS = {address: label for address, label in SITES}


def probe_start(debugger, command, result, internal_dict):
    target = debugger.GetSelectedTarget()
    launch = lldb.SBLaunchInfo([])
    launch.SetLaunchFlags(lldb.eLaunchFlagStopAtEntry)
    error = lldb.SBError()
    process = target.Launch(launch, error)
    if error.Fail():
        print("PROBE launch failed: %s" % error.GetCString())
        return
    module = target.FindModule(target.GetExecutable())
    if not module:
        print("PROBE no main module")
        return
    header = module.GetObjectFileHeaderAddress().GetLoadAddress(target)
    slide = header - TEXT_VMADDR
    global SLIDE
    SLIDE = slide
    print("PROBE slide=0x%x header=0x%x" % (slide, header))
    for address, label in SITES:
        breakpoint = target.BreakpointCreateByAddress(address + slide)
        breakpoint.SetScriptCallbackFunction("lldb_probe.on_hit")
        if hasattr(breakpoint, "SetAutoContinue"):
            breakpoint.SetAutoContinue(True)
        print("PROBE site %s at 0x%x -> valid=%s" %
              (label, address + slide, breakpoint.IsValid()))
    process.Continue()


def on_hit(frame, breakpoint_location, internal_dict):
    thread = frame.GetThread()
    process = thread.GetProcess()
    address = breakpoint_location.GetAddress().GetLoadAddress(
        process.GetTarget()) - SLIDE
    name = LABELS.get(address, hex(address))
    groups = frame.GetRegisters()
    registers = groups.GetValueAtIndex(0)
    values = []
    for index in range(min(registers.GetNumChildren(), 30)):
        child = registers.GetChildAtIndex(index)
        values.append("%s=%s" % (child.GetName(), child.GetValue()))
    print("PROBE HIT %s tid=%s %s" %
          (name, thread.GetThreadID(), " ".join(values)))
    if name == "bitset_load":
        error = lldb.SBError()
        control = int.from_bytes(
            bytes(process.ReadMemory(
                int(frame.FindRegister("x0").GetValue(), 16), 8, error)),
            "little")
        table = int.from_bytes(
            bytes(process.ReadMemory(control + 8, 8, error)), "little")
        words = []
        for index in range(8):
            raw = bytes(process.ReadMemory(
                table + index * 8, 8, error))
            words.append(hex(int.from_bytes(raw, "little")))
        print("PROBE TABLE control=%#x table=%#x words=%s" %
              (control, table, " ".join(words)))
        bucket = []
        for index in range(16, 24):
            raw = bytes(process.ReadMemory(
                table + index * 8, 8, error))
            bucket.append(hex(int.from_bytes(raw, "little")))
        print("PROBE BUCKET table+0x80 words=%s" % " ".join(bucket))
    return False


def __lldb_init_module(debugger, internal_dict):
    debugger.HandleCommand(
        "command script add -f lldb_probe.probe_start probe_start")
