# bt.gdb: runs a Replay test program until it aborts, then shows where the
# exception's unwinding stopped: the backtrace, the first frame gdb can't
# name (its instructions and mapping), and the process's memory map.
set pagination off
set confirm off
run
bt
python
f = gdb.newest_frame()
while f is not None:
    print("frame %d pc=%#x %s" % (f.level(), f.pc(), f.name()))
    if f.name() is None:
        gdb.execute("x/16i %#x" % f.pc())
        gdb.execute("info symbol %#x" % f.pc())
        break
    f = f.older()
end
info proc mappings
