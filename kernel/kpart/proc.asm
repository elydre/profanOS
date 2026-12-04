;*****************************************************************************;
;   === proc.asm : 2024 ===                                                   ;
;                                                                             ;
;    Process switch and fork entry                                 .pi0iq.    ;
;                                                                 d"  . `'b   ;
;    This file is part of profanOS and is released under          q. /|\  "   ;
;    the terms of the GNU General Public License                   `// \\     ;
;                                                                  //   \\    ;
;   === elydre : https://github.com/elydre/profanOS ===         #######  \\   ;
;*****************************************************************************;

global process_asm_switch
extern i_end_scheduler

%define STACK_WORD_SIZE 4
%define EFLAGS_IF 0x00000200

struc rgs
    .eax:    resd 1
    .ebx:    resd 1
    .ecx:    resd 1
    .edx:    resd 1
    .esi:    resd 1
    .edi:    resd 1
    .esp:    resd 1
    .ebp:    resd 1
    .eip:    resd 1
    .eflags: resd 1
    .cr3:    resd 1
endstruc

struc swctx
    .cr3:           resd 1
    .eflags:        resd 1
    .edi:           resd 1
    .esi:           resd 1
    .ebp:           resd 1
    .debut_esp:     resd 1
    .ebx:           resd 1
    .edx:           resd 1
    .ecx:           resd 1
    .eax:           resd 1
    .eip:           resd 1
    .save_regs:     resd 1
    .new_regs:      resd 1
endstruc

section .text
align 4
process_asm_switch:
    cli                                 ; disable interrupts

    pusha                               ; save general registers
    pushf                               ; save current flags

    mov    eax, cr3                     ; read current CR3
    push   eax                          ; save current CR3

    mov    eax, [esp+swctx.save_regs]   ; get save context

    mov    [eax+rgs.ebx], ebx           ; save EBX
    mov    [eax+rgs.ecx], ecx           ; save ECX
    mov    [eax+rgs.edx], edx           ; save EDX
    mov    [eax+rgs.esi], esi           ; save ESI
    mov    [eax+rgs.edi], edi           ; save EDI

    mov    ebx, [esp+swctx.eax]         ; get saved EAX
    mov    [eax+rgs.eax], ebx           ; save EAX

    mov    edx, [esp+swctx.debut_esp]   ; get entry ESP
    add    edx, STACK_WORD_SIZE         ; skip return address
    mov    [eax+rgs.esp], edx           ; save resumed ESP

    mov    ebx, [esp+swctx.ebp]         ; save EBP
    mov    [eax+rgs.ebp], ebx

    mov    ecx, [esp+swctx.eip]         ; save EIP
    mov    [eax+rgs.eip], ecx

    mov    ebx, [esp+swctx.eflags]      ; save EFLAGS
    mov    [eax+rgs.eflags], ebx

    pop    ebx                          ; restore current CR3
    mov    [eax+rgs.cr3], ebx           ; save CR3
    push   ebx                          ; keep stack layout

    ; now it is the new object
    mov    ebp, [esp+swctx.new_regs]    ; get target context

    mov    eax, [ebp+rgs.cr3]           ; restore CR3
    mov    cr3, eax

    mov    esp, [ebp+rgs.esp]           ; switch to target stack
    push   dword [ebp+rgs.eip]          ; stage resume address
    mov    eax, [ebp+rgs.eflags]        ; get target flags
    and    eax, ~EFLAGS_IF              ; keep interrupts masked
    push   eax                          ; stage target flags
    mov    ebx, [ebp+rgs.ebx]           ; restore EBX
    mov    ecx, [ebp+rgs.ecx]           ; restore ECX
    mov    edx, [ebp+rgs.edx]           ; restore EDX
    mov    esi, [ebp+rgs.esi]           ; restore ESI
    mov    edi, [ebp+rgs.edi]           ; restore EDI
    mov    eax, [ebp+rgs.eax]           ; restore EAX
    mov    ebp, [ebp+rgs.ebp]           ; restore EBP

    cld
    push   eax
    push   ecx
    push   edx
    call   i_end_scheduler
    pop    edx
    pop    ecx
    pop    eax

    popf                    ; restore target flags

    sti                     ; enable interrupts immediately after return
    ret                     ; this ends all
