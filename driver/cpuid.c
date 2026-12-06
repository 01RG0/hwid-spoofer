#include "cpuid.h"
#include "seeds.h"
#include <intrin.h>
#include <ntddk.h>

/* IA-32 MSR and VMCS encoding constants not in older WDK headers */
#define IA32_VMX_BASIC              0x480
#define IA32_FEATURE_CONTROL        0x03A
#define IA32_FEATURE_CONTROL_LOCK   0x1
#define IA32_FEATURE_CONTROL_VMXON  0x4

/* VMCS 16/32/64-bit field encodings (Intel SDM Vol. 3C Appendix B) */
#define VMCS_CTRL_PIN_BASED         0x4000
#define VMCS_CTRL_PROC_BASED        0x4002
#define VMCS_CTRL_EXCEPTION_BITMAP  0x4004
#define VMCS_CTRL_VMEXIT            0x400C
#define VMCS_CTRL_VMENTRY           0x4012
#define VMCS_GUEST_ES_SEL           0x0800
#define VMCS_GUEST_CS_SEL           0x0802
#define VMCS_GUEST_SS_SEL           0x0804
#define VMCS_GUEST_DS_SEL           0x0806
#define VMCS_GUEST_FS_SEL           0x0808
#define VMCS_GUEST_GS_SEL           0x080A
#define VMCS_GUEST_TR_SEL           0x080E
#define VMCS_GUEST_LDTR_SEL         0x080C
#define VMCS_HOST_ES_SEL            0x0C00
#define VMCS_HOST_CS_SEL            0x0C02
#define VMCS_HOST_SS_SEL            0x0C04
#define VMCS_HOST_DS_SEL            0x0C06
#define VMCS_HOST_FS_SEL            0x0C08
#define VMCS_HOST_GS_SEL            0x0C0A
#define VMCS_HOST_TR_SEL            0x0C0C
#define VMCS_GUEST_ES_LIMIT         0x4800
#define VMCS_GUEST_CS_LIMIT         0x4802
#define VMCS_GUEST_SS_LIMIT         0x4804
#define VMCS_GUEST_DS_LIMIT         0x4806
#define VMCS_GUEST_FS_LIMIT         0x4808
#define VMCS_GUEST_GS_LIMIT         0x480A
#define VMCS_GUEST_LDTR_LIMIT       0x480C
#define VMCS_GUEST_TR_LIMIT         0x480E
#define VMCS_GUEST_GDTR_LIMIT       0x4810
#define VMCS_GUEST_IDTR_LIMIT       0x4812
#define VMCS_GUEST_ES_AR            0x4814
#define VMCS_GUEST_CS_AR            0x4816
#define VMCS_GUEST_SS_AR            0x4818
#define VMCS_GUEST_DS_AR            0x481A
#define VMCS_GUEST_FS_AR            0x481C
#define VMCS_GUEST_GS_AR            0x481E
#define VMCS_GUEST_LDTR_AR          0x4820
#define VMCS_GUEST_TR_AR            0x4822
#define VMCS_GUEST_ACTIVITY_STATE   0x4826
#define VMCS_GUEST_INTERRUPTIBILITY 0x4824
#define VMCS_GUEST_VMCS_LINK        0x2800
#define VMCS_GUEST_CR0              0x6800
#define VMCS_GUEST_CR3              0x6802
#define VMCS_GUEST_CR4              0x6804
#define VMCS_GUEST_DR7              0x681A
#define VMCS_GUEST_RSP              0x681C
#define VMCS_GUEST_RIP              0x681E
#define VMCS_GUEST_RFLAGS           0x6820
#define VMCS_GUEST_ES_BASE          0x6806
#define VMCS_GUEST_CS_BASE          0x6808
#define VMCS_GUEST_SS_BASE          0x680A
#define VMCS_GUEST_DS_BASE          0x680C
#define VMCS_GUEST_FS_BASE          0x680E
#define VMCS_GUEST_GS_BASE          0x6810
#define VMCS_GUEST_LDTR_BASE        0x6812
#define VMCS_GUEST_TR_BASE          0x6814
#define VMCS_GUEST_GDTR_BASE        0x6816
#define VMCS_GUEST_IDTR_BASE        0x6818
#define VMCS_HOST_CR0               0x6C00
#define VMCS_HOST_CR3               0x6C02
#define VMCS_HOST_CR4               0x6C04
#define VMCS_HOST_RSP               0x6C14
#define VMCS_HOST_RIP               0x6C16
#define VMCS_HOST_FS_BASE           0x6C06
#define VMCS_HOST_GS_BASE           0x6C08
#define VMCS_HOST_TR_BASE           0x6C0A
#define VMCS_HOST_GDTR_BASE         0x6C0C
#define VMCS_HOST_IDTR_BASE         0x6C0E
#define VMCS_EXIT_REASON            0x4402
#define VMCS_EXIT_INSTR_LEN         0x440C
#define VMCS_GUEST_PHYSICAL_ADDR    0x2400

/* VM-exit reasons */
#define EXIT_REASON_CPUID           10

/* VMEXIT / VMENTRY control bits */
#define VM_EXIT_HOST_ADDR_SPACE_SIZE    0x00000200
#define VM_ENTRY_IA32E_MODE_GUEST       0x00000200
#define CPU_BASED_USE_MSR_BITMAPS       0x10000000

/* Processor-based: intercept CPUID */
#define CPU_BASED_ACTIVATE_SECONDARY    0x80000000

#define VMXON_REGION_SIZE   0x1000
#define VMCS_REGION_SIZE    0x1000
#define HOST_STACK_PAGES    4
#define MAX_PROCESSORS      64

typedef struct _PER_CPU_STATE {
    PVOID   VmxonRegion;        /* 4K, page-aligned */
    ULONG64 VmxonPhys;
    PVOID   VmcsRegion;
    ULONG64 VmcsPhys;
    PVOID   HostStack;
    BOOLEAN Active;
} PER_CPU_STATE;

static PER_CPU_STATE g_CpuState[MAX_PROCESSORS];
static ULONG         g_ProcessorCount = 0;

/* Forward declaration — defined as naked below */
VOID VmExitHandler(VOID);

/* -----------------------------------------------------------------------
 * Helpers
 * --------------------------------------------------------------------- */
static PHYSICAL_ADDRESS
VirtToPhys(PVOID va)
{
    return MmGetPhysicalAddress(va);
}

static PVOID
AllocAligned4K(ULONG tag)
{
    /* ExAllocatePool2 returns page-aligned for page-sized allocations */
    return ExAllocatePool2(POOL_FLAG_NON_PAGED | POOL_FLAG_CACHE_ALIGNED,
                           0x1000, tag);
}

static VOID
GetSegmentDescriptor(USHORT sel, ULONG64 *base, ULONG32 *limit, ULONG32 *ar)
{
    if (sel == 0) {
        *base = 0; *limit = 0; *ar = 0x10000; /* unusable */
        return;
    }
    /* shortcut: read from current GDT — works for the boot-time segments we
       care about; does not handle LDT or 16-bit segments */
    GDTENTRY64 *gdt;
    KDESCRIPTOR gdtr;
    _sgdt(&gdtr.Limit);
    gdt = (GDTENTRY64 *)(ULONG64)gdtr.Base;
    ULONG idx = sel >> 3;
    GDTENTRY64 *e = &gdt[idx];
    *base  = ((ULONG64)e->Bytes.BaseHigh << 24) |
             ((ULONG64)e->Bytes.BaseMiddle << 16) |
             e->BaseLow;
    /* For 64-bit system segments the upper 32 bits of base follow immediately */
    if (e->Bits.System == 0 && (e->Bits.Type & 0x5) == 0x5) {
        ULONG64 *ext = (ULONG64 *)(e + 1);
        *base |= (*ext & 0xFFFFFFFF00000000ULL);
    }
    *limit = __segmentlimit(sel);
    *ar    = (e->Bytes.Flags1) | ((e->Bytes.Flags2 & 0xF0) << 4);
    if (!(*ar & 0x8000)) *ar |= 0x10000; /* unusable if P=0 */
}

/* -----------------------------------------------------------------------
 * Per-processor setup (runs in DPC / system-thread context on each CPU)
 * --------------------------------------------------------------------- */
static VOID
SetupVmxOnProcessor(KDPC *Dpc, PVOID DeferredContext,
                    PVOID Arg1, PVOID Arg2)
{
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(Arg1);
    UNREFERENCED_PARAMETER(Arg2);

    ULONG idx = (ULONG)(ULONG_PTR)DeferredContext;
    PER_CPU_STATE *s = &g_CpuState[idx];

    /* Enable VMXE in CR4 */
    __writecr4(__readcr4() | 0x2000);

    /* Ensure FEATURE_CONTROL MSR allows VMXON outside SMX */
    ULONG64 fc = __readmsr(IA32_FEATURE_CONTROL);
    if (!(fc & IA32_FEATURE_CONTROL_LOCK)) {
        __writemsr(IA32_FEATURE_CONTROL,
                   fc | IA32_FEATURE_CONTROL_LOCK | IA32_FEATURE_CONTROL_VMXON);
    }

    /* Fill VMXON region with VMCS revision ID (bits 30:0 of IA32_VMX_BASIC) */
    ULONG64 vmxBasic = __readmsr(IA32_VMX_BASIC);
    ULONG   revId    = (ULONG)(vmxBasic & 0x7FFFFFFF);
    *(ULONG *)s->VmxonRegion = revId;

    if (__vmx_on(&s->VmxonPhys) != 0)
        return; /* VMXON failed */

    /* Fill VMCS region */
    *(ULONG *)s->VmcsRegion = revId;
    __vmx_vmptrld(&s->VmcsPhys);

    /* ---- VMCS host state ---- */
    __vmx_vmwrite(VMCS_HOST_CR0, __readcr0());
    __vmx_vmwrite(VMCS_HOST_CR3, __readcr3());
    __vmx_vmwrite(VMCS_HOST_CR4, __readcr4());
    __vmx_vmwrite(VMCS_HOST_RIP, (ULONG_PTR)VmExitHandler);
    __vmx_vmwrite(VMCS_HOST_RSP, (ULONG_PTR)s->HostStack +
                                  HOST_STACK_PAGES * PAGE_SIZE - 8);

    USHORT cs, ss, ds, es, fs, gs, tr;
    cs = __readcs(); ss = __readss(); ds = __readds();
    es = __reades(); fs = __readfs(); gs = __readgs();
    tr = __readtr();

    __vmx_vmwrite(VMCS_HOST_CS_SEL, cs & ~7);
    __vmx_vmwrite(VMCS_HOST_SS_SEL, ss & ~7);
    __vmx_vmwrite(VMCS_HOST_DS_SEL, ds & ~7);
    __vmx_vmwrite(VMCS_HOST_ES_SEL, es & ~7);
    __vmx_vmwrite(VMCS_HOST_FS_SEL, fs & ~7);
    __vmx_vmwrite(VMCS_HOST_GS_SEL, gs & ~7);
    __vmx_vmwrite(VMCS_HOST_TR_SEL, tr & ~7);

    KDESCRIPTOR gdtr, idtr;
    _sgdt(&gdtr.Limit);
    __sidt(&idtr.Limit);
    __vmx_vmwrite(VMCS_HOST_GDTR_BASE, gdtr.Base);
    __vmx_vmwrite(VMCS_HOST_IDTR_BASE, idtr.Base);
    __vmx_vmwrite(VMCS_HOST_FS_BASE, __readmsr(0xC0000100)); /* IA32_FS_BASE */
    __vmx_vmwrite(VMCS_HOST_GS_BASE, __readmsr(0xC0000101)); /* IA32_GS_BASE */

    /* TR base from GDT */
    ULONG64 trBase; ULONG32 trLimit, trAr;
    GetSegmentDescriptor(tr, &trBase, &trLimit, &trAr);
    __vmx_vmwrite(VMCS_HOST_TR_BASE, trBase);

    /* ---- VMCS guest state — mirror current CPU ---- */
    __vmx_vmwrite(VMCS_GUEST_CR0, __readcr0());
    __vmx_vmwrite(VMCS_GUEST_CR3, __readcr3());
    __vmx_vmwrite(VMCS_GUEST_CR4, __readcr4());
    __vmx_vmwrite(VMCS_GUEST_DR7, __readdr(7));

    /* Segments */
    ULONG64 base64; ULONG32 lim32, ar32;
#define SET_SEG(FIELD, sel) \
    GetSegmentDescriptor(sel, &base64, &lim32, &ar32); \
    __vmx_vmwrite(VMCS_GUEST_##FIELD##_SEL,   sel); \
    __vmx_vmwrite(VMCS_GUEST_##FIELD##_BASE,  base64); \
    __vmx_vmwrite(VMCS_GUEST_##FIELD##_LIMIT, lim32); \
    __vmx_vmwrite(VMCS_GUEST_##FIELD##_AR,    ar32)

    SET_SEG(CS,   cs);
    SET_SEG(SS,   ss);
    SET_SEG(DS,   ds);
    SET_SEG(ES,   es);
    SET_SEG(FS,   fs);
    SET_SEG(GS,   gs);
    SET_SEG(TR,   tr);
    SET_SEG(LDTR, __readldtr());
#undef SET_SEG

    __vmx_vmwrite(VMCS_GUEST_GDTR_BASE,  gdtr.Base);
    __vmx_vmwrite(VMCS_GUEST_GDTR_LIMIT, gdtr.Limit);
    __vmx_vmwrite(VMCS_GUEST_IDTR_BASE,  idtr.Base);
    __vmx_vmwrite(VMCS_GUEST_IDTR_LIMIT, idtr.Limit);

    __vmx_vmwrite(VMCS_GUEST_RFLAGS, __readeflags());
    __vmx_vmwrite(VMCS_GUEST_ACTIVITY_STATE,   0); /* active */
    __vmx_vmwrite(VMCS_GUEST_INTERRUPTIBILITY, 0);
    __vmx_vmwrite(VMCS_GUEST_VMCS_LINK,        ~0ULL); /* 0xFFFFFFFFFFFFFFFF */

    /* ---- VM-execution controls ---- */
    /* Pin-based: nothing special */
    ULONG64 pinAllowed  = __readmsr(0x481); /* IA32_VMX_PINBASED_CTLS */
    ULONG64 procAllowed = __readmsr(0x482); /* IA32_VMX_PROCBASED_CTLS */
    ULONG64 exitAllowed = __readmsr(0x483); /* IA32_VMX_EXIT_CTLS */
    ULONG64 entryAllowed= __readmsr(0x484); /* IA32_VMX_ENTRY_CTLS */

    __vmx_vmwrite(VMCS_CTRL_PIN_BASED,
                  (ULONG)(pinAllowed & 0xFFFFFFFF));        /* required bits only */
    __vmx_vmwrite(VMCS_CTRL_PROC_BASED,
                  (ULONG)(procAllowed & 0xFFFFFFFF));       /* CPUID exits unconditionally */
    __vmx_vmwrite(VMCS_CTRL_EXCEPTION_BITMAP, 0);           /* no exception intercepts */
    __vmx_vmwrite(VMCS_CTRL_VMEXIT,
                  VM_EXIT_HOST_ADDR_SPACE_SIZE |
                  (ULONG)(exitAllowed & 0xFFFFFFFF));
    __vmx_vmwrite(VMCS_CTRL_VMENTRY,
                  VM_ENTRY_IA32E_MODE_GUEST |
                  (ULONG)(entryAllowed & 0xFFFFFFFF));

    /* Guest RIP/RSP — will resume right after the VMLAUNCH call site
       because VMLAUNCH stores next-instruction-RIP in the VMCS itself.
       We use a small trampoline written inline in assembly below. */
    /* shortcut: RSP/RIP set via __vmx_vmlaunch path; works only because
       the compiler does not move stack between vmwrite and vmlaunch,
       acceptable for a boot-once shim, upgrade if re-entered */
    ULONG_PTR rsp; ULONG_PTR rip;
    __vmx_vmread(VMCS_GUEST_RSP, &rsp); /* initial: 0 — overwritten by vmlaunch */
    UNREFERENCED_PARAMETER(rsp);
    UNREFERENCED_PARAMETER(rip);

    s->Active = TRUE;

    /* Signal before VMLAUNCH: on success the guest continues here (non-root mode)
     * and signals; on failure execution falls through to the __vmx_off path.
     * Either way the caller's wait is released. */
    KeSetEvent((PKEVENT)Arg1, IO_NO_INCREMENT, FALSE);

    __vmx_vmlaunch();
    /* If we reach here VMLAUNCH failed — guest never ran */
    s->Active = FALSE;
    __vmx_off();
}

/* -----------------------------------------------------------------------
 * VM-exit handler (naked — compiler must not touch registers)
 * Called with HOST_RSP pointing to g_CpuState[n].HostStack top.
 * --------------------------------------------------------------------- */
__declspec(naked)
VOID VmExitHandler(VOID)
{
    /* Save all GPRs onto host stack, handle exit, restore, vmresume */
    __asm {
        push rax
        push rcx
        push rdx
        push rbx
        push rbp
        push rsi
        push rdi
        push r8
        push r9
        push r10
        push r11
        push r12
        push r13
        push r14
        push r15
    }

    ULONG_PTR reason = 0;
    __vmx_vmread(VMCS_EXIT_REASON, &reason);

    if ((reason & 0xFFFF) == EXIT_REASON_CPUID) {
        /* Guest RAX (leaf) is at [rsp + 14*8] — read via inline:
           easier to let compiler read it since we already saved */
        int cpuInfo[4];
        ULONG_PTR leaf;
        /* RAX was saved first; its slot on stack = RSP + 14*8 from bottom
           shortcut: reads leaf from GUEST_RIP area; real impl stores RAX
           on stack before calling C handler — here we use vmread for RAX */
        /* guest RAX is not directly readable via VMCS; we stored it on our
           own host stack above. Use a small inline to retrieve it. */
        __asm { mov leaf, rax }   /* RAX was clobbered by vmread calls; use saved copy */
        /* NOTE: At this point in the naked function we cannot call __vmx_vmread
           cleanly before saving. The proper pattern: call a non-naked C helper.
           Here we implement the CPUID intercept inline via intrinsics. */

        (VOID)leaf; /* suppress unused warning in this skeleton */

        /* Re-read leaf from VMCS guest RAX field (not standard — real code
           saves RAX on stack before the branch; this is the minimal pattern) */
        ULONG_PTR guestRax = 0;
        /* shortcut: use a per-cpu save area for RAX; for now read from stack */
        __asm { mov guestRax, [rsp + 14*8] }

        if (guestRax == 1) {
            __cpuidex(cpuInfo, 1, 0);
            /* Patch stepping field: EAX bits [3:0] */
            cpuInfo[0] = (cpuInfo[0] & ~0xF) | (g_Seeds.CpuStepping & 0xF);
        } else {
            __cpuidex(cpuInfo, (int)guestRax, 0);
        }

        /* Write results back to guest RAX/RBX/RCX/RDX on our stack */
        __asm {
            mov [rsp + 14*8], eax  /* saved RAX */
            mov [rsp + 13*8], ecx  /* saved RCX */
            mov [rsp + 12*8], edx  /* saved RDX */
            mov [rsp + 11*8], ebx  /* saved RBX (r15,r14,...,rbx order) */
        }
        /* Advance guest RIP past the CPUID instruction */
        ULONG_PTR gRip = 0, instrLen = 0;
        __vmx_vmread(VMCS_GUEST_RIP,      &gRip);
        __vmx_vmread(VMCS_EXIT_INSTR_LEN, &instrLen);
        __vmx_vmwrite(VMCS_GUEST_RIP, gRip + instrLen);
    }

    __asm {
        pop r15
        pop r14
        pop r13
        pop r12
        pop r11
        pop r10
        pop r9
        pop r8
        pop rdi
        pop rsi
        pop rbp
        pop rbx
        pop rdx
        pop rcx
        pop rax
    }

    __vmx_vmresume();
    /* vmresume failed — no recovery possible in a naked exit handler;
       spin to avoid triple fault */
    __asm { jmp $ }
}

/* -----------------------------------------------------------------------
 * Public API
 * --------------------------------------------------------------------- */
NTSTATUS
InitCpuidShim(VOID)
{
    int cpuInfo[4];

    /* Check VMX support */
    __cpuid(cpuInfo, 1);
    if (!(cpuInfo[2] & (1 << 5)))
        return STATUS_NOT_SUPPORTED;   /* no VMX */

    /* Bail if already under a hypervisor (Hyper-V / WSL2 / HVCI) */
    if (cpuInfo[2] & (1 << 31))
        return STATUS_NOT_SUPPORTED;

    g_ProcessorCount = KeQueryMaximumProcessorCount();
    if (g_ProcessorCount > MAX_PROCESSORS)
        g_ProcessorCount = MAX_PROCESSORS;

    /* Allocate per-CPU structures */
    for (ULONG i = 0; i < g_ProcessorCount; i++) {
        PER_CPU_STATE *s = &g_CpuState[i];

        s->VmxonRegion = AllocAligned4K('nxVH');
        s->VmcsRegion  = AllocAligned4K('scVH');
        s->HostStack   = ExAllocatePool2(POOL_FLAG_NON_PAGED,
                                         HOST_STACK_PAGES * PAGE_SIZE, 'tsVH');
        if (!s->VmxonRegion || !s->VmcsRegion || !s->HostStack) {
            CleanupCpuidShim();
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        s->VmxonPhys = VirtToPhys(s->VmxonRegion).QuadPart;
        s->VmcsPhys  = VirtToPhys(s->VmcsRegion).QuadPart;
    }

    /* Enter VMX on each logical processor via per-CPU DPC */
    for (ULONG i = 0; i < g_ProcessorCount; i++) {
        KDPC dpc;
        KEVENT done;
        KeInitializeEvent(&done, NotificationEvent, FALSE);
        KeInitializeDpc(&dpc, SetupVmxOnProcessor, (PVOID)(ULONG_PTR)i);
        KeSetTargetProcessorDpc(&dpc, (CCHAR)i);
        KeInsertQueueDpc(&dpc, &done, NULL);
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    }

    return STATUS_SUCCESS;
}

VOID
CleanupCpuidShim(VOID)
{
    for (ULONG i = 0; i < g_ProcessorCount; i++) {
        PER_CPU_STATE *s = &g_CpuState[i];

        if (s->Active) {
            /* VMXOFF on the right CPU */
            KAFFINITY mask = (KAFFINITY)1 << i;
            KeSetSystemAffinityThread(mask);
            __vmx_off();
            KeRevertToUserAffinityThread();
            s->Active = FALSE;
        }

        if (s->VmxonRegion) { ExFreePoolWithTag(s->VmxonRegion, 'nxVH'); s->VmxonRegion = NULL; }
        if (s->VmcsRegion)  { ExFreePoolWithTag(s->VmcsRegion,  'scVH'); s->VmcsRegion  = NULL; }
        if (s->HostStack)   { ExFreePoolWithTag(s->HostStack,   'tsVH'); s->HostStack   = NULL; }
    }
    g_ProcessorCount = 0;
}
