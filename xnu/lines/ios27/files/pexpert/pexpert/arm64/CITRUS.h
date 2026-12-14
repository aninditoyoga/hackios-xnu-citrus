/*
 * Copyright (c) 2026 HakiOS (citrus port). All rights reserved.
 *
 * @APPLE_OSREFERENCE_LICENSE_HEADER_START@
 * This file is distributed under the terms of the Apple Public Source License Version 2.0 (APSL-2.0), as the rest of
 * this tree; see APPLE_LICENSE at the top of the tree.
 * @APPLE_OSREFERENCE_LICENSE_HEADER_END@
 */
/*
 * Board config for the POCO M3 ("citrus", Qualcomm SM6115 / Snapdragon 662 / Kamorta):
 * 4x Kryo 260 Silver (Cortex-A53, MPIDR 0..3) + 4x Kryo 260 Gold (Cortex-A73, MPIDR 0x100..0x103),
 * ARMv8.0 (no PAN, no LSE, no PAC), Adreno 610 GPU, GICv3, PSCI.
 *
 * Based on VAYU.h (SM8150) using Scion's generic ARMv8 SWEET layer (nos_arm_asm, nos_arm_pmap,
 * sweet_secondary_entry, pe_fiq.c GICv3 Group 1, SweetCPU PSCI CPU_ON, sweet_a64e.c).
 * Any SWEET && !A5XELTE && !FRANKEL && !VAYU && !CITRUS early-framebuffer address paths
 * (e.g. 0x9c000000) must exclude CITRUS (citrus UEFI Display Reserved is at 0x5C000000).
 *
 * SM6115-specific notes:
 *  - No PAN (__ARM_PAN_AVAILABLE__ 0): Kryo 260 (Cortex-A73 / A53) is ARMv8.0 and traps on
 *    MSR PAN; any PAN writes in SWEET/arm_init must check ID_AA64MMFR1_EL1 or !CITRUS.
 *  - Two clusters of four (MPIDR 0..3 and 0x100..0x103): unlike VAYU (all cores in Aff1),
 *    citrus maps cores 0..3 to Aff1=0,Aff0=0..3 and 4..7 to Aff1=1,Aff0=0..3.
 *  - Virtual timer INTID 27 (standard ARM EL1 virtual timer PPI, as in citrus gic_v3_irq.c).
 *  - GICR stride 0x20000 (RD_base + SGI_base per CPU).
 *  - CNTVCT 32-bit wrap: Qualcomm's virtual CNTVCT on SM6115 wraps at 32 bits (needs
 *    ml_extend_cntvct()-style high-bit accumulation in timebase).
 *  - Page size: 4K hardware page tables (ARM_PGSHIFT 12, !__ARM_16K_PG__), because ARMv8.0
 *    Cortex-A53 / Cortex-A73 lack TGran16 in ID_AA64MMFR0_EL1 (same as A5XELTE/HEROLTE).
 */

#ifndef _PEXPERT_ARM64_CITRUS_H
#define _PEXPERT_ARM64_CITRUS_H

#define NO_MONITOR                1
#define NO_ECORE                  1

/* The generic layer and this board */
#define SWEET                     1
#define CITRUS                    1

/*
 * Eight cores total: 4x Kryo 260 Silver (Cortex-A53, 0..3) + 4x Kryo 260 Gold (Cortex-A73, 0x100..0x103).
 * One CPU boots unless cpus=N says otherwise (machine_routines.c).
 */
#define SWEET_SMP_MAX_CPUS        8

#define ARM_ARCH_TIMER
#define __ARM_ARCH__              8
#define __ARM_VMSA__              8
#define __ARM_VFP__               4
#define __ARM_COHERENT_CACHE__    1
#define __ARM_DEBUG__             7
#define __ARM_ENABLE_SWAP__       1
#define __ARM_V8_CRYPTO_EXTENSIONS__ 1
#define __ARM_PAN_AVAILABLE__     0       /* SM6115 (Cortex-A73/A53) is ARMv8.0 without PAN */

#define HAS_GIC_V3                1

#ifndef ASSEMBLER
#define PLATFORM_PANIC_LOG_DISABLED
#endif /* ! ASSEMBLER */

#define SWEET_VTIMER_INTID        27      /* EL1 virtual timer PPI (citrus gic_v3_irq.c) */
#define SWEET_IPI_SGI             1       /* SGI used for cross-CPU signals */
#define GIC_SPURIOUS_IRQ          1023    /* IRQ no. for GIC spurious interrupt */
#define GICR_PE_SIZE              0x20000 /* Size of each redistributor region (RD + SGI) */

/*
 * Console: phone logs go through the loader's ring; QEMU virt uses PL011 from DT "serial-device".
 */
#define PL011_UART                1

/* GICv3 register definitions; see GICv3 spec (Arm IHI 0069G). */
#define GICD_CTLR                 0x0

/* Non-secure view of GICD_CTLR (DS=0) */
#define GICD_CTLR_ENABLEGRP1      0x1
#define GICD_CTLR_ENABLEGRP1A     0x2
#define GICD_CTLR_ARE_NS          0x10
#define GICD_CTLR_RWP             0x80000000

#define GICR_TYPER                              0x08
#define GICR_WAKER                              0x14
#define GICR_IGROUPR0                           0x10080
#define GICR_ISENABLER0                         0x10100
#define GICR_IPRIORITYR0                        0x10400

#define GICR_TYPER_AFFINITY_VALUE_SHIFT         32
#define GICR_TYPER_LAST                         0x10

#define GICR_WAKER_PROCESSORSLEEP               0x2
#define GICR_WAKER_CHILDRENASLEEP               0x4

#define ICC_CTLR_EOIMODE                        0x2

#define ICC_SRE_SRE                             0x1
/* End of GICv3 register definitions */

#endif /* ! _PEXPERT_ARM64_CITRUS_H */

