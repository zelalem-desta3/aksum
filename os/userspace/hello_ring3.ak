// Freestanding Ring-3 Userland Example Binary for AKSUM OS

@no_mangle
pub func _start() -> never {
    unsafe {
        // Trigger syscall interrupt 0x80 and idle
        cpu_int(0x80);
        while true {
            asm("pause");
        }
    }
}
