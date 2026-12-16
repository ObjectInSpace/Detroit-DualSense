/* SPDX-License-Identifier: GPL-3.0-or-later
 * Additional permission under GPLv3 section 7: see LICENSE.
 * Copyright (C) 2026 amock (GitHub ObjectInSpace) */
/*
 * Forwarding entry points for the stand-in libScePad.dll.
 *
 * Each export jumps through dsfix_fn[index]. The first call resolves the table
 * (dsfix_resolve), preserving the argument registers rcx, rdx, r8, r9 and
 * xmm0-xmm3, then jumps. The jump is a tail jump, so the target returns
 * straight to the game.
 */
    .intel_syntax noprefix
    .text

.macro THUNK name, idx
    .globl \name
    .p2align 4
\name:
    mov     rax, qword ptr [rip + dsfix_fn + \idx * 8]
    test    rax, rax
    jz      1f
    jmp     rax
1:
    push    rcx
    push    rdx
    push    r8
    push    r9
    sub     rsp, 0x68
    movdqu  xmmword ptr [rsp + 0x20], xmm0
    movdqu  xmmword ptr [rsp + 0x30], xmm1
    movdqu  xmmword ptr [rsp + 0x40], xmm2
    movdqu  xmmword ptr [rsp + 0x50], xmm3
    call    dsfix_resolve
    movdqu  xmm0, xmmword ptr [rsp + 0x20]
    movdqu  xmm1, xmmword ptr [rsp + 0x30]
    movdqu  xmm2, xmmword ptr [rsp + 0x40]
    movdqu  xmm3, xmmword ptr [rsp + 0x50]
    add     rsp, 0x68
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    jmp     qword ptr [rip + dsfix_fn + \idx * 8]
.endm

    THUNK scePadClose, 0
    THUNK scePadGetControllerInformation, 1
    THUNK scePadGetJackState, 2
    THUNK scePadGetParticularMode, 3
    THUNK scePadInit, 4
    THUNK scePadIsSupportedAudioFunction, 5
    THUNK scePadOpen, 6
    THUNK scePadRead, 7
    THUNK scePadReadState, 8
    THUNK scePadResetLightBar, 9
    THUNK scePadResetOrientation, 10
    THUNK scePadSetAngularVelocityDeadbandState, 11
    THUNK scePadSetAudioOutPath, 12
    THUNK scePadSetLightBar, 13
    THUNK scePadSetMotionSensorState, 14
    THUNK scePadSetParticularMode, 15
    THUNK scePadSetTiltCorrectionState, 16
    THUNK scePadSetVibration, 17
    THUNK scePadSetVolumeGain, 18
    THUNK scePadGetContainerIdInformation, 19
    THUNK scePadGetControllerBusType, 20
    THUNK scePadGetControllerType, 21
    THUNK scePadGetHandle, 22
    THUNK scePadGetTriggerEffectState, 23
    THUNK scePadInit2, 24
    THUNK scePadInit3, 25
    THUNK scePadIsControllerUpdateRequired, 26
    THUNK scePadSetAngularVelocityBiasCorrectionState, 27
    THUNK scePadSetTriggerEffect, 28
    THUNK scePadSetVibrationMode, 29
    THUNK scePadTerminate, 30
