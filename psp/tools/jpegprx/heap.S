/* MIPS EABI user-module call. newlib's allocator uses the application's
   globals. Switch GP for the callback and restore this module before return. */
.set noreorder
.text
.align 2
.globl jgr_jpeg_call
.ent jgr_jpeg_call
jgr_jpeg_call:
    addiu $sp,$sp,-32
    sw    $ra,28($sp)
    sw    $gp,24($sp)
    move  $t9,$a0
    move  $gp,$a1
    move  $a0,$a2
    jalr  $t9
    move  $a1,$a3
    lw    $gp,24($sp)
    lw    $ra,28($sp)
    jr    $ra
    addiu $sp,$sp,32
.end jgr_jpeg_call
