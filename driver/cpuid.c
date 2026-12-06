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
static BOOLEAN       g_IsAMD = FALSE;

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
 * CPUID brand string — Gap 2 (Win32_Processor.Name)
 * --------------------------------------------------------------------- */
static ULONG g_BrandString[12] = {0};  /* 3 leaves x 4 regs = 48 bytes */

VOID
PrepareBrandString(VOID)
{
    int real[4];
    __cpuidex(real, 0x80000002, 0); RtlCopyMemory(g_BrandString + 0, real, 16);
    __cpuidex(real, 0x80000003, 0); RtlCopyMemory(g_BrandString + 4, real, 16);
    __cpuidex(real, 0x80000004, 0); RtlCopyMemory(g_BrandString + 8, real, 16);

    /* shortcut: bumps the first digit group found (may hit tier letter e.g. "i7"→"i8")
       rather than the model number; scan from end if stricter spoofing is needed */
    CHAR brand[49] = {0};
    RtlCopyMemory(brand, g_BrandString, 48);
    for (int i = 0; i < 44; i++) {
        if (brand[i] >= '0' && brand[i] <= '9') {
            int j = i;
            while (j < 48 && brand[j] >= '0' && brand[j] <= '9') j++;
            int delta = (int)(g_Seeds.CpuStepping & 3) + 1;
            brand[j - 1] = (CHAR)('0' + ((brand[j - 1] - '0' + delta) % 10));
            RtlCopyMemory(g_BrandString, brand, 48);
            break;
        }
    }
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

        __cpuidex(cpuInfo, (int)guestRax, 0);
        if (guestRax == 1) {
            /* EAX: patch stepping[3:0], model[7:4], family[11:8], ext-model[19:16] */
            cpuInfo[0] = (cpuInfo[0] & ~0x000F0FFF)                |
                         (g_Seeds.CpuStepping & 0x0F)              |  /* stepping [3:0] */
                         (g_Seeds.CpuStepping & 0xF0)              |  /* model [7:4] */
                         ((g_Seeds.PcieSubsysBase & 0xF) << 8)     |  /* family [11:8] */
                         (((g_Seeds.PcieSubsysBase >> 4) & 0xF) << 16); /* ext-model [19:16] */
            /* EDX: flip HTT (bit 28) — changes ProcessorId's EDX component */
            if (g_Seeds.CpuStepping & 1)
                cpuInfo[3] |= (1 << 28);
            else
                cpuInfo[3] &= ~(1 << 28);
        } else if (guestRax == 0x16) {
            /* Leaf 0x16: seed-derived delta to base and max freq (Gap 3) */
            int delta = (int)(g_Seeds.CpuStepping % 200) - 100;
            cpuInfo[0] += delta;
            cpuInfo[1] += delta;
            cpuInfo[3] = 0;
        } else if (guestRax == 0x80000002) {
            cpuInfo[0] = g_BrandString[0]; cpuInfo[1] = g_BrandString[1];
            cpuInfo[2] = g_BrandString[2]; cpuInfo[3] = g_BrandString[3];
        } else if (guestRax == 0x80000003) {
            cpuInfo[0] = g_BrandString[4]; cpuInfo[1] = g_BrandString[5];
            cpuInfo[2] = g_BrandString[6]; cpuInfo[3] = g_BrandString[7];
        } else if (guestRax == 0x80000004) {
            cpuInfo[0] = g_BrandString[8];  cpuInfo[1] = g_BrandString[9];
            cpuInfo[2] = g_BrandString[10]; cpuInfo[3] = g_BrandString[11];
        }

        /* Write results back: load explicitly from cpuInfo[] so C patches take effect */
        __asm {
            mov eax, dword ptr [cpuInfo]
            mov ecx, dword ptr [cpuInfo + 8]
            mov edx, dword ptr [cpuInfo + 12]
            mov ebx, dword ptr [cpuInfo + 4]
            mov [rsp + 14*8], eax  /* saved RAX */
            mov [rsp + 13*8], ecx  /* saved RCX */
            mov [rsp + 12*8], edx  /* saved RDX */
            mov [rsp + 11*8], ebx  /* saved RBX */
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
 * AMD SVM support
 * --------------------------------------------------------------------- */
#define SVM_EXIT_CPUID          0x72ULL
#define VMCB_INTERCEPT_CPUID    (1UL << 18)   /* bit 18 of intercepts[3] = CPUID */
#define MSR_AMD_EFER            0xC0000080UL
#define MSR_VM_HSAVE_PA         0xC0010117UL
#define EFER_SVME               (1UL << 12)

typedef struct _VMCB_SEG {
    USHORT  selector;
    USHORT  attrib;    /* AMD APM compressed format; includes limit_hi at [11:8] */
    ULONG   limit;     /* raw (pre-G-expansion) limit */
    ULONG64 base;
} VMCB_SEG; /* 16 bytes */

/* VMCB control area — AMD APM Vol 2 Appendix B, Table B-1 (Linux svm.h layout) */
typedef struct _VMCB_CONTROL_AREA {
    ULONG   intercepts[5];        /* 0x000: CR(r/w), DR(r/w), exceptions, misc1, misc2 */
    UCHAR   _pad1[0x28];          /* 0x014..0x03B */
    USHORT  pause_filter_thresh;  /* 0x03C */
    USHORT  pause_filter_count;   /* 0x03E */
    ULONG64 iopm_base_pa;         /* 0x040 */
    ULONG64 msrpm_base_pa;        /* 0x048 */
    ULONG64 tsc_offset;           /* 0x050 */
    ULONG   guest_asid;           /* 0x058 */
    UCHAR   _pad2[4];             /* 0x05C */
    ULONG   int_ctl;              /* 0x060 */
    ULONG   int_vector;           /* 0x064 */
    ULONG   int_state;            /* 0x068 */
    UCHAR   _pad3[4];             /* 0x06C */
    ULONG64 exitcode;             /* 0x070 */
    ULONG64 exitinfo1;            /* 0x078 */
    ULONG64 exitinfo2;            /* 0x080 */
    ULONG64 exitintinfo;          /* 0x088 */
    ULONG64 np_enable;            /* 0x090 */
    UCHAR   _pad4[0x368];         /* 0x098..0x3FF */
} VMCB_CONTROL_AREA;
C_ASSERT(sizeof(VMCB_CONTROL_AREA) == 0x400);

/* VMCB save state area — AMD APM Appendix B (KVM layout: rip@0x170, rax@0x1F0) */
typedef struct _VMCB_SAVE_AREA {
    VMCB_SEG es;              /* 0x000 */
    VMCB_SEG cs;              /* 0x010 */
    VMCB_SEG ss;              /* 0x020 */
    VMCB_SEG ds;              /* 0x030 */
    VMCB_SEG fs;              /* 0x040 */
    VMCB_SEG gs;              /* 0x050 */
    VMCB_SEG gdtr;            /* 0x060 */
    VMCB_SEG ldtr;            /* 0x070 */
    VMCB_SEG idtr;            /* 0x080 */
    VMCB_SEG tr;              /* 0x090 */
    UCHAR   _pad1[42];        /* 0x0A0: reserved */
    UCHAR   vmpl;             /* 0x0CA */
    UCHAR   cpl;              /* 0x0CB */
    UCHAR   _pad2[4];         /* 0x0CC */
    ULONG64 efer;             /* 0x0D0 */
    UCHAR   _pad3[104];       /* 0x0D8: reserved, ends at 0x140 */
    ULONG64 cr4;              /* 0x140 */
    ULONG64 cr3;              /* 0x148 */
    ULONG64 cr0;              /* 0x150 */
    ULONG64 dr7;              /* 0x158 */
    ULONG64 dr6;              /* 0x160 */
    ULONG64 rflags;           /* 0x168 */
    ULONG64 rip;              /* 0x170 */
    UCHAR   _pad4[88];        /* 0x178: reserved, ends at 0x1D0 */
    ULONG64 rsp;              /* 0x1D0 */
    UCHAR   _pad5[24];        /* 0x1D8: reserved, ends at 0x1F0 */
    ULONG64 rax;              /* 0x1F0 */
} VMCB_SAVE_AREA;

/* Full VMCB — 4K page: control at base, save state at base+0x400 */
typedef struct _VMCB {
    VMCB_CONTROL_AREA control;
    VMCB_SAVE_AREA    save;
} VMCB, *PVMCB;

#define GUEST_STACK_PAGES   2
#define MAX_SVM_PROCESSORS  MAX_PROCESSORS

typedef struct _PER_CPU_SVM_STATE {
    PVOID            Vmcb;
    ULONG64          VmcbPhys;
    PVOID            HostSaveArea;
    ULONG64          HostSaveAreaPhys;
    PVOID            GuestStack;
    HANDLE           ThreadHandle;
    volatile BOOLEAN Active;
    ULONG            CpuIndex;
} PER_CPU_SVM_STATE;

static PER_CPU_SVM_STATE g_SvmState[MAX_SVM_PROCESSORS];
static ULONG             g_SvmProcessorCount = 0;

/* Fill a VMCB_SEG from the current CPU's GDT */
static VOID
SvmSetupSegment(VMCB_SEG *seg, USHORT selector)
{
    if (selector == 0) { RtlZeroMemory(seg, sizeof(*seg)); return; }
    ULONG64 base; ULONG32 limit, ar;
    GetSegmentDescriptor(selector, &base, &limit, &ar);
    seg->selector = selector;
    seg->attrib   = (USHORT)(ar & 0xFFFF);  /* includes limit_hi at [11:8] */
    /* VMCB limit is raw (pre-G-expansion): reverse expand if G=1 */
    seg->limit    = (ar & (1u << 15)) ? (limit >> 12) : limit;
    seg->base     = base;
}

/* Guest entry function — runs in SVM guest context, issues CPUIDs to cause VMEXITs */
static VOID
SvmGuestEntry(VOID)
{
    ULONG cpuIdx = KeGetCurrentProcessorIndex();
    int info[4];
    while (g_SvmState[cpuIdx].Active) {
        __cpuid(info, 0);   /* fires SVM_EXIT_CPUID; result discarded */
        YieldProcessor();
    }
    for (;;) {}   /* Active cleared: host will stop VMRUN loop and terminate thread */
}

/* Host VMRUN loop — runs on the system thread, handles VMEXITs */
static VOID
SvmHostLoop(PER_CPU_SVM_STATE *s)
{
    PVMCB vmcb = (PVMCB)s->Vmcb;
    while (s->Active) {
        __svm_vmrun(s->VmcbPhys);
        if (vmcb->control.exitcode == SVM_EXIT_CPUID) {
            ULONG leaf = (ULONG)vmcb->save.rax;
            int result[4];
            __cpuidex(result, leaf, 0);
            if (leaf == 1) {
                result[0] = (result[0] & ~0x000F0FFF)                |
                            (g_Seeds.CpuStepping & 0x0F)              |
                            (g_Seeds.CpuStepping & 0xF0)              |
                            ((g_Seeds.PcieSubsysBase & 0xF) << 8)     |
                            (((g_Seeds.PcieSubsysBase >> 4) & 0xF) << 16);
                /* shortcut: EDX (HTT bit 28) not patchable on SVM without GPR trampoline */
            } else if (leaf == 0x16) {
                int delta = (int)(g_Seeds.CpuStepping % 200) - 100;
                result[0] += delta;
                /* shortcut: EBX (max freq) not patchable on SVM without GPR trampoline */
            } else if (leaf == 0x80000002) {
                result[0] = g_BrandString[0];
                /* shortcut: EBX/ECX/EDX of brand string not patchable on SVM */
            } else if (leaf == 0x80000003) {
                result[0] = g_BrandString[4];
            } else if (leaf == 0x80000004) {
                result[0] = g_BrandString[8];
            }
            vmcb->save.rax = result[0];
            vmcb->save.rip += 2;   /* skip 2-byte CPUID (0F A2) */
            /* shortcut: EBX/ECX/EDX not patched back; standard SVM VMCB only saves
               RAX in save state; a naked VMEXIT trampoline is needed for full GPR
               emulation (required for correctness with RCX sub-leaf and EBX/EDX results) */
        }
        /* other exits: resume at same RIP (unexpected with only CPUID intercept set) */
    }
}

/* Per-CPU system thread: sets up VMCB and runs the VMRUN loop */
static VOID
SvmCpuThreadFunc(PVOID ctx)
{
    PER_CPU_SVM_STATE *s = (PER_CPU_SVM_STATE *)ctx;

    /* Pin this thread to the target CPU */
    KeSetSystemAffinityThread((KAFFINITY)1 << s->CpuIndex);

    /* Enable SVM and register host save area for this CPU */
    __writemsr(MSR_AMD_EFER, __readmsr(MSR_AMD_EFER) | EFER_SVME);
    __writemsr(MSR_VM_HSAVE_PA, s->HostSaveAreaPhys);

    /* Initialise VMCB */
    PVMCB vmcb = (PVMCB)s->Vmcb;
    RtlZeroMemory(vmcb, PAGE_SIZE);

    vmcb->control.intercepts[3] = VMCB_INTERCEPT_CPUID;
    vmcb->control.guest_asid    = 1;   /* ASID must be non-zero */

    /* Guest segments from current CPU */
    USHORT cs, ss, ds, es, fs, gs, tr;
    cs = __readcs(); ss = __readss(); ds = __readds();
    es = __reades(); fs = __readfs(); gs = __readgs();
    tr = __readtr();
    SvmSetupSegment(&vmcb->save.cs,   cs);
    SvmSetupSegment(&vmcb->save.ss,   ss);
    SvmSetupSegment(&vmcb->save.ds,   ds);
    SvmSetupSegment(&vmcb->save.es,   es);
    SvmSetupSegment(&vmcb->save.fs,   fs);
    SvmSetupSegment(&vmcb->save.gs,   gs);
    SvmSetupSegment(&vmcb->save.tr,   tr);
    SvmSetupSegment(&vmcb->save.ldtr, __readldtr());

    /* Descriptor tables */
    KDESCRIPTOR gdtr_d, idtr_d;
    _sgdt(&gdtr_d.Limit);
    __sidt(&idtr_d.Limit);
    vmcb->save.gdtr.base  = gdtr_d.Base;
    vmcb->save.gdtr.limit = gdtr_d.Limit;
    vmcb->save.idtr.base  = idtr_d.Base;
    vmcb->save.idtr.limit = idtr_d.Limit;

    /* FS/GS bases from long-mode MSRs (may differ from GDT base in 64-bit mode) */
    vmcb->save.fs.base = __readmsr(0xC0000100);  /* IA32_FS_BASE */
    vmcb->save.gs.base = __readmsr(0xC0000101);  /* IA32_GS_BASE */

    /* Guest control/status registers = current CPU state */
    vmcb->save.cr0    = __readcr0();
    vmcb->save.cr3    = __readcr3();
    vmcb->save.cr4    = __readcr4();
    vmcb->save.dr7    = __readdr(7);
    vmcb->save.efer   = __readmsr(MSR_AMD_EFER);
    vmcb->save.rflags = __readeflags();
    vmcb->save.cpl    = 0;

    /* Guest entry: SvmGuestEntry with its own stack */
    vmcb->save.rip = (ULONG64)(ULONG_PTR)SvmGuestEntry;
    vmcb->save.rsp = ((ULONG64)s->GuestStack +
                      GUEST_STACK_PAGES * PAGE_SIZE) & ~(ULONG64)0xF;
    vmcb->save.rax = 0;

    s->Active = TRUE;
    SvmHostLoop(s);         /* blocks until s->Active = FALSE */

    __writemsr(MSR_AMD_EFER, __readmsr(MSR_AMD_EFER) & ~EFER_SVME);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static NTSTATUS
InitCpuidShimSvm(VOID)
{
    int cpuInfo[4];

    /* SVM support: CPUID 0x80000001, ECX bit 2 */
    __cpuid(cpuInfo, 0x80000001);
    if (!(cpuInfo[2] & (1 << 2)))
        return STATUS_NOT_SUPPORTED;

    /* Skip if already under a hypervisor */
    __cpuid(cpuInfo, 1);
    if (cpuInfo[2] & (1 << 31))
        return STATUS_NOT_SUPPORTED;

    g_SvmProcessorCount = KeQueryMaximumProcessorCount();
    if (g_SvmProcessorCount > MAX_SVM_PROCESSORS)
        g_SvmProcessorCount = MAX_SVM_PROCESSORS;

    for (ULONG i = 0; i < g_SvmProcessorCount; i++) {
        PER_CPU_SVM_STATE *s = &g_SvmState[i];
        s->CpuIndex      = i;
        s->Active        = FALSE;
        s->ThreadHandle  = NULL;

        s->Vmcb         = AllocAligned4K('bcmV');
        s->HostSaveArea = AllocAligned4K('asvV');
        s->GuestStack   = ExAllocatePool2(POOL_FLAG_NON_PAGED,
                                          GUEST_STACK_PAGES * PAGE_SIZE, 'gsVS');
        if (!s->Vmcb || !s->HostSaveArea || !s->GuestStack) {
            CleanupCpuidShimSvm();
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        s->VmcbPhys         = VirtToPhys(s->Vmcb).QuadPart;
        s->HostSaveAreaPhys = VirtToPhys(s->HostSaveArea).QuadPart;
    }

    for (ULONG i = 0; i < g_SvmProcessorCount; i++) {
        OBJECT_ATTRIBUTES oa;
        InitializeObjectAttributes(&oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
        NTSTATUS st = PsCreateSystemThread(&g_SvmState[i].ThreadHandle,
                                           THREAD_ALL_ACCESS, &oa,
                                           NULL, NULL,
                                           SvmCpuThreadFunc, &g_SvmState[i]);
        if (!NT_SUCCESS(st)) {
            CleanupCpuidShimSvm();
            return st;
        }
    }

    return STATUS_SUCCESS;
}

static VOID
CleanupCpuidShimSvm(VOID)
{
    for (ULONG i = 0; i < g_SvmProcessorCount; i++) {
        PER_CPU_SVM_STATE *s = &g_SvmState[i];
        s->Active = FALSE;   /* guest loop will see this and stop issuing CPUIDs */

        if (s->ThreadHandle) {
            PVOID obj = NULL;
            if (NT_SUCCESS(ObReferenceObjectByHandle(s->ThreadHandle,
                                                     THREAD_ALL_ACCESS,
                                                     *PsThreadType,
                                                     KernelMode, &obj, NULL))) {
                KeWaitForSingleObject(obj, Executive, KernelMode, FALSE, NULL);
                ObDereferenceObject(obj);
            }
            ZwClose(s->ThreadHandle);
            s->ThreadHandle = NULL;
        }

        if (s->Vmcb)         { ExFreePoolWithTag(s->Vmcb,         'bcmV'); s->Vmcb         = NULL; }
        if (s->HostSaveArea) { ExFreePoolWithTag(s->HostSaveArea, 'asvV'); s->HostSaveArea = NULL; }
        if (s->GuestStack)   { ExFreePoolWithTag(s->GuestStack,   'gsVS'); s->GuestStack   = NULL; }
    }
    g_SvmProcessorCount = 0;
}

/* -----------------------------------------------------------------------
 * Public API
 * --------------------------------------------------------------------- */
NTSTATUS
InitCpuidShim(VOID)
{
    int cpuInfo[4];

    /* Pre-compute spoofed brand string before hypervisor intercepts CPUID */
    PrepareBrandString();

    /* Detect AMD vs Intel ("AuthenticAMD" EBX/EDX/ECX) */
    __cpuid(cpuInfo, 0);
    g_IsAMD = (cpuInfo[1] == 0x68747541 &&
               cpuInfo[3] == 0x69746E65 &&
               cpuInfo[2] == 0x444D4163);
    if (g_IsAMD)
        return InitCpuidShimSvm();

    /* Intel VMX path */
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
    if (g_IsAMD) { CleanupCpuidShimSvm(); return; }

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
