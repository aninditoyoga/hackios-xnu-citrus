/*
 * POCO M3 (citrus, Qualcomm SM6115 / Kamorta) MPSS modem bring-up.
 *
 * Completely inert unless boot-arg `citrus_modem=N` is set (N >= 1).
 * Hardware addresses come from citrus-assets/citrus.dtb (see docs/citrus-dts-notes.md):
 *   - SMEM:        0x46000000 (2 MiB, smem_region@46000000), TCSR mutex 3 at 0x00343000
 *   - MPSS PIL:    0x4ab00000 (105 MiB, modem_region@4ab00000), PAS ID 4, SMEM crash ID 421
 *   - SMP2P:       items 428 (ours) and 435 (theirs), APCS IPC bit 14
 *   - APCS IPC:    0x0f111008 (mailbox@0f111000 qcom,bengal-apcs-hmss-global, offset 8)
 *   - GLINK/QRTR:  AP-Modem partition (0, 1), items 478/479/480, channel "IPCRTR", APCS bit 12
 *
 * Boot-args:
 *   citrus_modem=1         Read-only survey of SMEM, partitions, SMP2P items, and APCS
 *   citrus_modem=2         Also load fw/modem.mdt + modem.bNN via TrustZone PAS and boot MPSS
 *   citrus_modem=3         Also bring up GLINK "IPCRTR" + QRTR service discovery + QMI transport
 *   citrus_modem_wait=S    Seconds to wait for SMP2P err-ready (default 15)
 *   citrus_modem_listen=S  Seconds to listen for QRTR services (default 15, max 86400)
 *   citrus_modem_keep=1    Keep MPSS + QRTR up until kernel stop/return (ignores listen timeout)
 *   citrus_modem_again=1   Allow restarting MPSS if previous run shut down without stop-ack
 *   citrus_modem_dirty=1   Skip PAS shutdown when leaving (debug only)
 *   citrus_modem_pause=MS  Delay before TrustZone/SMEM writes in bring-up (default 500)
 *   citrus_modem_return=1  Return to xnuloader once bring-up finishes
 */
#include <kern/clock.h>
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <mach/vm_param.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include <sys/systm.h>
#include <sys/vnode.h>
#include <sys/vnode_internal.h>
#include <vm/memory_types.h>
#include <vm/vm_kern.h>
#include <sys/redwood_input.h>
#include <sys/redwood_qrtr.h>

extern vm_offset_t ml_io_map(vm_offset_t phys_addr, vm_size_t size);
extern vm_offset_t ml_io_map_unmappable(vm_offset_t phys_addr, vm_size_t size, unsigned int flags);
extern void ml_io_unmap(vm_offset_t addr, vm_size_t sz);
extern uint64_t kvtophys(vm_offset_t va);
extern void loader_return(void);
extern kern_return_t thread_terminate(thread_t thread);
extern vm_offset_t pe_arm_get_soc_base_phys(void);
extern const uint8_t *redwood_image_file(const char *dir, const char *name, uint64_t *size, int *disk_out);

extern lck_mtx_t redwood_smem_alloc_lock;

static LCK_GRP_DECLARE(citrus_modem_lock_group, "citrus-modem");
static LCK_MTX_DECLARE(modem_lock, &citrus_modem_lock_group);
static LCK_MTX_DECLARE(glink_lock, &citrus_modem_lock_group);
static LCK_MTX_DECLARE(qrtr_lock, &citrus_modem_lock_group);
static LCK_MTX_DECLARE(qrtr_calling, &citrus_modem_lock_group);

/* SM6115 (citrus) hardware constants from docs/citrus-dts-notes.md */
#define CITRUS_SOC_BASE         0x00400000UL
#define SMEM_PHYS               0x46000000UL
#define SMEM_SIZE               0x00200000u
#define SMEM_CANARY             0xa5a5
#define SMEM_AP                 0
#define SMEM_MODEM              1
#define SMEM_GLOBAL             0xffff

#define TCSR_MUTEX_3_PHYS       0x00343000UL
#define TCSR_LOCK_US            1u

#define MODEM_MEMORY            0x4ab00000UL
#define MODEM_MEMORY_SIZE       0x06900000u
#define PAS_MODEM               4u

#define APCS_IPC_PHYS           0x0f111008UL
#define APCS_BIT_GLINK          12u
#define APCS_BIT_SMP2P          14u

#define ITEM_CRASH_REASON       421u
#define ITEM_SMP2P_OURS         428u
#define ITEM_SMP2P_THEIRS       435u
#define ITEM_GLINK_DESCRIPTOR   478u
#define ITEM_GLINK_OUR_QUEUE    479u
#define ITEM_GLINK_THEIR_QUEUE  480u

/* TrustZone SCM PAS calls */
#define SCM_64                  (1ull << 30)
#define SCM_SIP                 (2ull << 24)
#define SCM_CALL(svc, cmd)      (((uint64_t)(svc) << 8) | (cmd))
#define SCM_PAS_INIT_IMAGE      SCM_CALL(2, 1)
#define SCM_PAS_MEM_SETUP       SCM_CALL(2, 2)
#define SCM_PAS_AUTH_AND_RESET  SCM_CALL(2, 5)
#define SCM_PAS_SHUTDOWN        SCM_CALL(2, 6)
#define SCM_ONE_VALUE           1
#define SCM_THREE_VALUES        3
#define SCM_VALUE_AND_BUFFER    (2 | (2 << 6))
#define SCM_INTERRUPTED         1

/* SMP2P constants */
#define SMP2P_MAGIC             0x504d5324u
#define SMP2P_VERSION           1u
#define SMP2P_RESTART_ACKS      1u
#define SMP2P_RESTART_DONE      (1u << 0)
#define SMP2P_RESTART_ACK       (1u << 1)
#define SMP2P_AT_VERSION        4u
#define SMP2P_AT_FLAGS          16u
#define SMP2P_AT_VALUE(i)       (36u + 20u * (i))

#define MODEM_FATAL             (1u << 0)
#define MODEM_READY             (1u << 1)
#define MODEM_HANDOVER          (1u << 2)
#define MODEM_STOP_ACK          (1u << 3)
#define MODEM_STOP_BIT          (1u << 0)

/* GLINK constants */
#define GLINK_OUR_TAIL          0u
#define GLINK_OUR_HEAD          4u
#define GLINK_THEIR_TAIL        8u
#define GLINK_THEIR_HEAD        12u
#define GLINK_RESERVE           16u
#define GLINK_VERSION_1         1u
#define GLINK_INTENT_REUSE      1u
#define GLINK_CHANNEL           "IPCRTR"
#define GLINK_US                1u

enum {
	GLINK_VERSION = 0, GLINK_VERSION_ACK = 1, GLINK_OPEN = 2, GLINK_CLOSE = 3,
	GLINK_OPEN_ACK = 4, GLINK_INTENT = 5, GLINK_DONE = 6,
	GLINK_INTENT_REQUEST = 7, GLINK_INTENT_REQUEST_ACK = 8,
	GLINK_DATA = 9, GLINK_CLOSE_ACK = 11, GLINK_DATA_MORE = 12,
	GLINK_READ_NOTIFY = 13, GLINK_DONE_REUSE = 14, GLINK_SIGNALS = 15,
};

/* QRTR constants */
#define QRTR_US                 1u
#define QRTR_CONTROL            0xfffffffeu
#define QRTR_FIRST_PORT         0x4000u
#define REDWOOD_QRTR_MAX        8192u
#define QRTR_DATA               1u
#define QRTR_HELLO              2u
#define QRTR_BYE                3u
#define QRTR_NEW_SERVER         4u
#define QRTR_DEL_SERVER         5u
#define QRTR_DEL_CLIENT         6u
#define QRTR_RESUME_TX          7u

#define MAX_SEGMENTS            48u

struct smem_table_entry {
	uint32_t offset, size, flags;
	uint16_t host0, host1;
	uint32_t cacheline, reserved[7];
};
struct smem_table {
	uint8_t magic[4];
	uint32_t version, count, reserved[5];
};
struct smem_partition {
	uint8_t magic[4];
	uint32_t host0, host1, size, free_uncached, free_cached, reserved[3];
};
struct smem_entry {
	uint16_t canary, item;
	uint32_t size;
	uint16_t padding_data, padding_header;
	uint32_t reserved;
};
struct smem_item {
	uint32_t item, offset, size;
};

struct smp2p {
	uint32_t magic;
	uint32_t version;
	uint16_t local, remote, total, valid;
	uint32_t flags;
	struct {
		char name[16];
		uint32_t value;
	} entry[16];
};

struct glink_message {
	uint16_t command, param1;
	uint32_t param2;
};
struct glink_packet {
	struct glink_packet *next;
	uint32_t length;
	uint8_t data[];
};

struct qrtr_header {
	uint32_t version, type, from_node, from_port, confirm, size, to_node, to_port;
};
struct qrtr_control {
	uint32_t command, words[4];
};
struct citrus_qrtr_port {
	uint32_t number;
	redwood_qrtr_receive_t receive;
	redwood_qrtr_server_t server;
	void *context;
	struct {
		uint32_t service, instance;
		bool asked, fresh;
	} lookups[4];
};

static uint32_t level, wait_s = 15, listen_s = 15, pause_ms = 500;
static uint32_t keep_up, allow_again, dirty_stop;
static volatile bool leaving;
static bool modem_started, stopped_by_word;

static const volatile uint8_t *smem;
static vm_offset_t apcs_ipc;
static vm_offset_t tcsr_mutex;

static uint32_t our_item;
static bool smp2p_agreed, smp2p_restart_acks, smp2p_restart_acked;

static struct {
	const uint8_t *header;
	uint32_t header_size, segments, total_size;
	struct {
		const uint8_t *file;
		uint32_t file_size, memory_size, at;
	} segment[MAX_SEGMENTS];
} image;

static struct {
	uint32_t descriptor, ours, ours_size, theirs, theirs_size;
	bool up, broken, agreed, asked, acknowledged, open;
	bool request_answered, request_granted;
	uint32_t features, their_channel, our_intent_count;
	struct {
		uint32_t id, size;
		bool there, in_use;
	} their_intents[64];
	struct {
		uint32_t size, fill;
		uint8_t *data;
	} our_intents[24];
	struct glink_packet *first, *last;
} glink;

static struct citrus_qrtr_port qrtr_ports[16];
static struct {
	uint32_t service, instance, node, port;
	bool there;
} qrtr_servers[64];
static uint32_t qrtr_peer, qrtr_next_port = QRTR_FIRST_PORT, qrtr_hellos;
static volatile bool link_wanted, link_runs;
static thread_t link_thread_is;

/* ---- low-level helpers ------------------------------------------------------------------------------- */

static uint64_t
now_us(void)
{
	uint64_t ns;

	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / 1000;
}

static void
sleep_us(uint32_t us)
{
	if (leaving) {
		uint64_t until = now_us() + us;

		while (now_us() < until) {
		}
	} else {
		delay_for_interval(us, NSEC_PER_USEC);
	}
}

static void
sleep_ms(uint32_t ms)
{
	sleep_us(ms * 1000);
}

static void
settle(void)
{
	__asm__ volatile ("dsb sy");
}

static uint32_t __attribute__((noinline))
rd32(vm_offset_t addr)
{
	uint32_t v;

	__asm__ volatile ("ldr %w0, [%1]" : "=r" (v) : "r" (addr) : "memory");
	return v;
}

static void __attribute__((noinline))
wr32(vm_offset_t addr, uint32_t v)
{
	__asm__ volatile ("str %w0, [%1]" : : "r" (v), "r" (addr) : "memory");
}

static void
hold(void)
{
	if (pause_ms != 0 && !leaving) {
		sleep_ms(pause_ms);
	}
}

static void
apcs_ring(uint32_t bit)
{
	if (apcs_ipc == 0) {
		apcs_ipc = ml_io_map(APCS_IPC_PHYS, PAGE_SIZE);
	}
	if (apcs_ipc != 0) {
		settle();
		wr32(apcs_ipc, 1u << bit);
	}
}

/* ---- SMEM & SMP2P ------------------------------------------------------------------------------------ */

static bool
smem_peek(uint64_t offset, void *to, uint32_t size)
{
	if (smem == NULL) {
		smem = (const volatile uint8_t *)ml_io_map_unmappable(SMEM_PHYS, SMEM_SIZE, VM_WIMG_WCOMB);
	}
	if (smem == NULL || offset + size > SMEM_SIZE) {
		return false;
	}
	for (uint32_t i = 0; i < size; i++) {
		((uint8_t *)to)[i] = smem[offset + i];
	}
	return true;
}

static void
smem_poke(uint32_t offset, uint32_t value)
{
	wr32((vm_offset_t)smem + offset, value);
}

static uint32_t
smem_word(uint32_t offset)
{
	return rd32((vm_offset_t)smem + offset);
}

static uint32_t
smem_partition(uint16_t one, uint16_t other, uint32_t *cacheline, uint32_t *size)
{
	struct smem_table table;
	struct smem_table_entry entry;
	struct smem_partition hdr;

	if (!smem_peek(SMEM_SIZE - 0x1000, &table, sizeof(table)) ||
	    memcmp(table.magic, "$TOC", 4) != 0 || table.version != 1 || table.count > 64) {
		return 0;
	}
	for (uint32_t i = 0; i < table.count; i++) {
		if (!smem_peek(SMEM_SIZE - 0x1000 + sizeof(table) + i * sizeof(entry), &entry, sizeof(entry)) ||
		    entry.offset == 0 || entry.size == 0) {
			continue;
		}
		if (!((entry.host0 == one && entry.host1 == other) || (entry.host0 == other && entry.host1 == one))) {
			continue;
		}
		if ((uint64_t)entry.offset + entry.size > SMEM_SIZE - 0x1000 ||
		    !smem_peek(entry.offset, &hdr, sizeof(hdr)) ||
		    memcmp(hdr.magic, "$PRT", 4) != 0 || hdr.size != entry.size) {
			return 0;
		}
		*cacheline = entry.cacheline;
		*size = entry.size;
		return entry.offset;
	}
	return 0;
}

static unsigned
smem_items(uint32_t partition, uint32_t cacheline, struct smem_item *found, unsigned max)
{
	struct smem_partition hdr;
	struct smem_entry entry;
	uint32_t at, step_back;
	unsigned count = 0;

	if (partition == 0 || !smem_peek(partition, &hdr, sizeof(hdr)) ||
	    hdr.free_uncached > hdr.size || hdr.free_cached > hdr.size) {
		return 0;
	}
	for (at = sizeof(hdr); at + sizeof(entry) <= hdr.free_uncached;) {
		if (!smem_peek(partition + at, &entry, sizeof(entry)) || entry.canary != SMEM_CANARY || entry.size > hdr.size) {
			break;
		}
		if (count < max) {
			found[count].item = entry.item;
			found[count].offset = partition + at + sizeof(entry) + entry.padding_header;
			found[count].size = entry.size - entry.padding_data;
		}
		count++;
		at += sizeof(entry) + entry.padding_header + entry.size;
	}
	if (cacheline == 0 || (cacheline & (cacheline - 1))) {
		return count;
	}
	step_back = ((uint32_t)sizeof(entry) + cacheline - 1) & ~(cacheline - 1);
	for (at = hdr.size - step_back; at > hdr.free_cached && at < hdr.size;) {
		if (!smem_peek(partition + at, &entry, sizeof(entry)) || entry.canary != SMEM_CANARY || entry.size > at) {
			break;
		}
		if (count < max) {
			found[count].item = entry.item;
			found[count].offset = partition + at - entry.size;
			found[count].size = entry.size - entry.padding_data;
		}
		count++;
		if (entry.size + step_back > at) {
			break;
		}
		at -= entry.size + step_back;
	}
	return count;
}

static uint32_t
smem_item(uint16_t item, uint32_t *size)
{
	static struct smem_item found[256];
	uint32_t hosts[2][2] = { { SMEM_AP, SMEM_MODEM }, { SMEM_GLOBAL, SMEM_GLOBAL } };

	for (unsigned h = 0; h < 2; h++) {
		uint32_t cacheline = 0, part_size = 0;
		uint32_t part = smem_partition((uint16_t)hosts[h][0], (uint16_t)hosts[h][1], &cacheline, &part_size);
		unsigned count = smem_items(part, cacheline, found, 256);

		for (unsigned i = 0; i < count && i < 256; i++) {
			if (found[i].item == item) {
				*size = found[i].size;
				return found[i].offset;
			}
		}
	}
	return 0;
}

static bool
modem_words(struct smp2p *words)
{
	uint32_t size = 0, at = smem_item(ITEM_SMP2P_THEIRS, &size);

	if (at == 0 || size < sizeof(*words)) {
		return false;
	}
	return smem_peek(at, words, sizeof(*words)) && words->magic == SMP2P_MAGIC;
}

static int
smp2p_entry(const struct smp2p *words, const char *name)
{
	for (unsigned i = 0; i < words->valid && i < 16; i++) {
		if (strncmp(words->entry[i].name, name, sizeof(words->entry[i].name)) == 0) {
			return (int)i;
		}
	}
	return -1;
}

static uint32_t
modem_state(const struct smp2p *words)
{
	int idx = smp2p_entry(words, "slave-kernel");

	return idx < 0 ? 0 : words->entry[idx].value;
}

static void
show_crash_reason(void)
{
	char text[96];
	uint32_t size = 0, at = smem_item(ITEM_CRASH_REASON, &size);

	if (at == 0 || size == 0) {
		printf("citrus-modem: crash reason item %u not present\n", ITEM_CRASH_REASON);
		return;
	}
	bzero(text, sizeof(text));
	smem_peek(at, text, size < sizeof(text) - 1 ? size : sizeof(text) - 1);
	printf("citrus-modem: crash reason (%u bytes): \"%s\"\n", size, text[0] ? text : "(empty)");
}

static void
smp2p_ack_restart(const struct smp2p *theirs)
{
	struct smp2p ours;

	if (our_item == 0 || !smem_peek(our_item, &ours, sizeof(ours)) || ours.magic != SMP2P_MAGIC) {
		return;
	}
	if (!smp2p_agreed) {
		uint32_t features = (ours.version >> 8) & (theirs->version >> 8);

		if (features != (ours.version >> 8)) {
			smem_poke(our_item + SMP2P_AT_VERSION, (features << 8) | (ours.version & 0xff));
		}
		smp2p_restart_acks = (features & SMP2P_RESTART_ACKS) != 0;
		smp2p_agreed = true;
	}
	if (smp2p_restart_acks && ((theirs->flags & SMP2P_RESTART_DONE) != 0) != smp2p_restart_acked) {
		smp2p_restart_acked = !smp2p_restart_acked;
		smem_poke(our_item + SMP2P_AT_FLAGS,
		    (ours.flags & ~SMP2P_RESTART_ACK) | (smp2p_restart_acked ? SMP2P_RESTART_ACK : 0));
		apcs_ring(APCS_BIT_SMP2P);
	}
}

static bool
our_item_prepare(void)
{
	struct smem_partition hdr;
	struct smem_entry entry;
	uint32_t cacheline = 0, part_size = 0, part, size = 0, at;
	const uint32_t item_size = (sizeof(struct smp2p) + 7) & ~7u;
	const uint32_t need = sizeof(entry) + item_size;
	struct smp2p ours;
	bool ok = false;

	at = smem_item(ITEM_SMP2P_OURS, &size);
	if (at != 0 && size >= sizeof(ours)) {
		our_item = at;
		return true;
	}
	part = smem_partition(SMEM_AP, SMEM_MODEM, &cacheline, &part_size);
	if (part == 0) {
		printf("citrus-modem: no AP-Modem SMEM partition (0, 1)\n");
		return false;
	}
	lck_mtx_lock(&redwood_smem_alloc_lock);
	if (tcsr_mutex == 0) {
		tcsr_mutex = ml_io_map(TCSR_MUTEX_3_PHYS, PAGE_SIZE);
	}
	if (tcsr_mutex == 0) {
		goto out;
	}
	for (unsigned w = 0; w < 200; w++) {
		wr32(tcsr_mutex, TCSR_LOCK_US);
		settle();
		if (rd32(tcsr_mutex) == TCSR_LOCK_US) {
			break;
		}
		sleep_ms(5);
	}
	if (rd32(tcsr_mutex) != TCSR_LOCK_US) {
		printf("citrus-modem: TCSR mutex 3 busy (%#x)\n", rd32(tcsr_mutex));
		goto out;
	}
	if (!smem_peek(part, &hdr, sizeof(hdr)) || hdr.free_uncached + need > hdr.free_cached) {
		printf("citrus-modem: AP-Modem SMEM partition out of space\n");
		goto unlock_tcsr;
	}
	at = part + hdr.free_uncached;
	bzero(&entry, sizeof(entry));
	entry.canary = SMEM_CANARY;
	entry.item = ITEM_SMP2P_OURS;
	entry.size = item_size;
	for (uint32_t i = 0; i < sizeof(entry) / 4; i++) {
		smem_poke(at + 4 * i, ((const uint32_t *)&entry)[i]);
	}
	bzero(&ours, sizeof(ours));
	ours.magic = SMP2P_MAGIC;
	ours.version = SMP2P_VERSION | (SMP2P_RESTART_ACKS << 8);
	ours.local = SMEM_AP;
	ours.remote = SMEM_MODEM;
	ours.total = 16;
	ours.valid = 1;
	strlcpy(ours.entry[0].name, "master-kernel", sizeof(ours.entry[0].name));
	for (uint32_t i = 0; i < sizeof(ours) / 4; i++) {
		smem_poke(at + sizeof(entry) + 4 * i, ((const uint32_t *)&ours)[i]);
	}
	settle();
	smem_poke(part + __offsetof(struct smem_partition, free_uncached), hdr.free_uncached + need);
	settle();
	our_item = at + sizeof(entry);
	ok = true;
unlock_tcsr:
	wr32(tcsr_mutex, 0);
out:
	lck_mtx_unlock(&redwood_smem_alloc_lock);
	return ok;
}

static bool
modem_ask_to_stop(uint32_t timeout_ms)
{
	struct smp2p ours, theirs;
	int entry;

	if (our_item == 0) {
		uint32_t sz = 0;

		our_item = smem_item(ITEM_SMP2P_OURS, &sz);
		if (sz < sizeof(ours)) {
			our_item = 0;
		}
	}
	if (our_item == 0 || !smem_peek(our_item, &ours, sizeof(ours)) || ours.magic != SMP2P_MAGIC ||
	    (entry = smp2p_entry(&ours, "master-kernel")) < 0) {
		return false;
	}
	if (!modem_words(&theirs) || smp2p_entry(&theirs, "slave-kernel") < 0) {
		return false;
	}
	smem_poke(our_item + SMP2P_AT_VALUE((uint32_t)entry), ours.entry[entry].value | MODEM_STOP_BIT);
	apcs_ring(APCS_BIT_SMP2P);
	for (uint32_t waited = 0; waited < timeout_ms; waited += 10) {
		if (modem_words(&theirs) && (modem_state(&theirs) & MODEM_STOP_ACK)) {
			return true;
		}
		sleep_ms(10);
	}
	return false;
}

/* ---- TrustZone SCM PAS ------------------------------------------------------------------------------- */

static int32_t
scm_call(const char *what, uint64_t fn, uint64_t args, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t *ans)
{
	uint64_t session = 0;

	fn |= SCM_64 | SCM_SIP;
	printf("citrus-modem: TrustZone %s: smc %#llx (%#llx, %#llx, %#llx)\n", what, fn, a0, a1, a2);
	hold();
	for (int i = 0; i < 100; i++) {
		register uint64_t x0 __asm__("x0") = i == 0 ? fn : SCM_INTERRUPTED;
		register uint64_t x1 __asm__("x1") = args;
		register uint64_t x2 __asm__("x2") = a0;
		register uint64_t x3 __asm__("x3") = a1;
		register uint64_t x4 __asm__("x4") = a2;
		register uint64_t x5 __asm__("x5") = 0;
		register uint64_t x6 __asm__("x6") = session;
		register uint64_t x7 __asm__("x7") = 0;

		__asm__ volatile ("smc #0" : "+r" (x0), "+r" (x1), "+r" (x2), "+r" (x3), "+r" (x4), "+r" (x5), "+r" (x6),
		    "+r" (x7) : : "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory");
		session = x6;
		if (x0 != SCM_INTERRUPTED) {
			*ans = x1;
			return (int32_t)x0;
		}
	}
	return -1;
}

/* ---- Firmware ELF loading ---------------------------------------------------------------------------- */

static uint32_t
le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t
le16(const uint8_t *p)
{
	return (uint16_t)(p[0] | (p[1] << 8));
}

static bool
load_modem_firmware(void)
{
	uint64_t size = 0;
	uint32_t phoff, phentsize, phnum, min_pa = ~0u, max_pa = 0;

	bzero(&image, sizeof(image));
	image.header = redwood_image_file("fw", "modem.mdt", &size, NULL);
	if (image.header == NULL || size < 52 || size > PAGE_SIZE || memcmp(image.header, "\177ELF\1", 5) != 0) {
		printf("citrus-modem: fw/modem.mdt missing or invalid (size=%llu)\n", size);
		return false;
	}
	image.header_size = (uint32_t)size;
	phoff = le32(image.header + 28);
	phentsize = le16(image.header + 42);
	phnum = le16(image.header + 44);
	if (phentsize != 32 || phnum > MAX_SEGMENTS || phoff + phnum * 32 > image.header_size) {
		printf("citrus-modem: unsupported ELF header (phnum=%u)\n", phnum);
		return false;
	}
	for (uint32_t i = 0; i < phnum; i++) {
		const uint8_t *ph = image.header + phoff + i * 32;
		uint32_t type = le32(ph + 0), paddr = le32(ph + 12), filesz = le32(ph + 16);
		uint32_t memsz = le32(ph + 20), flags = le32(ph + 24);
		char name[24];
		uint64_t fsz = 0;

		if (type != 1 || memsz == 0 || ((flags >> 24) & 7u) == 2) {
			continue;
		}
		if (paddr < MODEM_MEMORY || (uint64_t)paddr + memsz > MODEM_MEMORY + MODEM_MEMORY_SIZE) {
			printf("citrus-modem: segment %u out of modem_region (%#x+%#x)\n", i, paddr, memsz);
			return false;
		}
		if (filesz > 0) {
			snprintf(name, sizeof(name), "modem.b%02u", i);
			image.segment[image.segments].file = redwood_image_file("fw", name, &fsz, NULL);
			if (image.segment[image.segments].file == NULL || fsz < filesz) {
				printf("citrus-modem: fw/%s missing or short (%llu < %u)\n", name, fsz, filesz);
				return false;
			}
		}
		image.segment[image.segments].file_size = filesz;
		image.segment[image.segments].memory_size = memsz;
		image.segment[image.segments].at = paddr - (uint32_t)MODEM_MEMORY;
		if (paddr < min_pa) {
			min_pa = paddr;
		}
		if (paddr + memsz > max_pa) {
			max_pa = paddr + memsz;
		}
		image.segments++;
	}
	if (image.segments == 0 || max_pa <= min_pa) {
		return false;
	}
	image.total_size = (max_pa - (uint32_t)MODEM_MEMORY + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
	printf("citrus-modem: firmware ready (%u loadable segments, span %#x bytes)\n", image.segments, image.total_size);
	return true;
}

static bool
write_modem_segments(void)
{
	volatile uint64_t *dst = (volatile uint64_t *)ml_io_map_unmappable(MODEM_MEMORY, MODEM_MEMORY_SIZE, VM_WIMG_WCOMB);

	if (dst == NULL) {
		printf("citrus-modem: cannot map modem_region %#lx\n", MODEM_MEMORY);
		return false;
	}
	for (unsigned s = 0; s < image.segments; s++) {
		volatile uint64_t *to = dst + image.segment[s].at / 8;

		if ((image.segment[s].at | image.segment[s].memory_size) & 7u) {
			ml_io_unmap((vm_offset_t)dst, MODEM_MEMORY_SIZE);
			return false;
		}
		for (uint32_t i = 0; i < image.segment[s].memory_size; i += 8) {
			uint64_t word = 0;

			for (unsigned b = 0; b < 8 && i + b < image.segment[s].file_size; b++) {
				word |= (uint64_t)image.segment[s].file[i + b] << (8 * b);
			}
			to[i / 8] = word;
		}
	}
	settle();
	ml_io_unmap((vm_offset_t)dst, MODEM_MEMORY_SIZE);
	return true;
}

/* ---- GLINK + QRTR ------------------------------------------------------------------------------------ */

static void
glink_reset(void)
{
	uint32_t sz = 0, desc = smem_item(ITEM_GLINK_DESCRIPTOR, &sz);

	if (desc != 0 && sz == 32) {
		smem_poke(desc + GLINK_OUR_HEAD, 0);
		smem_poke(desc + GLINK_THEIR_TAIL, 0);
		settle();
	}
}

static bool
glink_find(void)
{
	uint32_t sz = 0;

	glink.descriptor = smem_item(ITEM_GLINK_DESCRIPTOR, &sz);
	if (glink.descriptor == 0 || sz != 32) {
		return false;
	}
	glink.ours = smem_item(ITEM_GLINK_OUR_QUEUE, &glink.ours_size);
	glink.theirs = smem_item(ITEM_GLINK_THEIR_QUEUE, &glink.theirs_size);
	return glink.ours != 0 && glink.theirs != 0 && glink.ours_size >= 1024 && glink.theirs_size >= 1024;
}

static uint32_t
glink_waiting(void)
{
	uint32_t head = smem_word(glink.descriptor + GLINK_THEIR_HEAD);
	uint32_t tail = smem_word(glink.descriptor + GLINK_THEIR_TAIL);

	if (head >= glink.theirs_size || tail >= glink.theirs_size) {
		return 0;
	}
	return head >= tail ? head - tail : glink.theirs_size - tail + head;
}

static void
glink_peek(void *to, uint32_t offset, uint32_t count)
{
	uint32_t at = (smem_word(glink.descriptor + GLINK_THEIR_TAIL) + offset) % glink.theirs_size;

	for (uint32_t i = 0; i < count; i++) {
		((uint8_t *)to)[i] = smem[glink.theirs + (at + i) % glink.theirs_size];
	}
}

static void
glink_advance(uint32_t count)
{
	smem_poke(glink.descriptor + GLINK_THEIR_TAIL,
	    (smem_word(glink.descriptor + GLINK_THEIR_TAIL) + count) % glink.theirs_size);
}

static uint32_t
glink_room(void)
{
	uint32_t head = smem_word(glink.descriptor + GLINK_OUR_HEAD);
	uint32_t tail = smem_word(glink.descriptor + GLINK_OUR_TAIL);
	uint32_t room;

	if (head >= glink.ours_size || tail >= glink.ours_size) {
		return 0;
	}
	room = tail <= head ? glink.ours_size - head + tail : tail - head;
	return room < GLINK_RESERVE ? 0 : room - GLINK_RESERVE;
}

static bool
glink_put(const void *first, uint32_t first_len, const void *second, uint32_t second_len)
{
	volatile uint8_t *queue = (volatile uint8_t *)(uintptr_t)smem + glink.ours;
	uint32_t head = smem_word(glink.descriptor + GLINK_OUR_HEAD);
	uint32_t len = first_len + second_len, padded = (len + 7) & ~7u;

	if (!glink.up || glink_room() < padded) {
		return false;
	}
	for (uint32_t i = 0; i < padded; i++) {
		queue[(head + i) % glink.ours_size] = i < first_len ? ((const uint8_t *)first)[i] :
		    i < len ? ((const uint8_t *)second)[i - first_len] : 0;
	}
	settle();
	smem_poke(glink.descriptor + GLINK_OUR_HEAD, (head + padded) % glink.ours_size);
	apcs_ring(APCS_BIT_GLINK);
	return true;
}

static void
glink_say(unsigned cmd, uint32_t p1, uint32_t p2, const void *more, uint32_t more_len)
{
	struct glink_message m = { .command = (uint16_t)cmd, .param1 = (uint16_t)p1, .param2 = p2 };

	glink_put(&m, sizeof(m), more, more_len);
}

static bool
glink_offer(uint32_t size)
{
	uint32_t words[2] = { size, glink.our_intent_count + 1 }, i = glink.our_intent_count;

	if (i >= 24 || size == 0 || size > 0x10000) {
		return false;
	}
	if (glink.our_intents[i].data == NULL || glink.our_intents[i].size != size) {
		glink.our_intents[i].data = kalloc_data(size, Z_WAITOK | Z_ZERO);
	}
	if (glink.our_intents[i].data == NULL) {
		return false;
	}
	glink.our_intents[i].size = size;
	glink.our_intents[i].fill = 0;
	glink.our_intent_count++;
	glink_say(GLINK_INTENT, GLINK_US, 1, words, sizeof(words));
	return true;
}

static void
glink_pump(void)
{
	static const struct { uint32_t size, count; } intents[] = { { 0x800, 5 }, { 0x2000, 3 }, { 0x4400, 2 } };
	struct glink_message msg;
	uint32_t words[4];
	char name[33];

	while (glink.up && !glink.broken) {
		uint32_t waiting = glink_waiting(), length = sizeof(msg);

		if (waiting < sizeof(msg)) {
			return;
		}
		glink_peek(&msg, 0, sizeof(msg));
		if (msg.command == GLINK_OPEN) {
			length += msg.param2;
		} else if (msg.command == GLINK_INTENT) {
			length += 8 * msg.param2;
		} else if (msg.command == GLINK_DATA || msg.command == GLINK_DATA_MORE) {
			if (waiting < 16) {
				return;
			}
			glink_peek(words, 8, 8);
			length = 16 + words[0];
		}
		length = (length + 7) & ~7u;
		if (length > glink.theirs_size - 8) {
			glink.broken = true;
			return;
		}
		if (waiting < length) {
			return;
		}
		switch (msg.command) {
		case GLINK_VERSION:
			if (msg.param1 == GLINK_VERSION_1) {
				glink.features &= msg.param2;
			}
			glink_advance(length);
			glink_say(GLINK_VERSION_ACK, GLINK_VERSION_1, glink.features, NULL, 0);
			break;
		case GLINK_VERSION_ACK:
			glink_advance(length);
			if (msg.param1 == GLINK_VERSION_1 && msg.param2 == glink.features) {
				glink.agreed = true;
			}
			break;
		case GLINK_OPEN:
			bzero(name, sizeof(name));
			glink_peek(name, sizeof(msg), msg.param2 < sizeof(name) - 1 ? msg.param2 : sizeof(name) - 1);
			glink_advance(length);
			if (strcmp(name, GLINK_CHANNEL) != 0) {
				break;
			}
			glink.their_channel = msg.param1;
			glink_say(GLINK_OPEN_ACK, glink.their_channel, 0, NULL, 0);
			if (!glink.asked) {
				bzero(name, sizeof(name));
				strlcpy(name, GLINK_CHANNEL, sizeof(name));
				glink_say(GLINK_OPEN, GLINK_US, sizeof(GLINK_CHANNEL), name, (sizeof(GLINK_CHANNEL) + 7) & ~7u);
				glink.asked = true;
			}
			break;
		case GLINK_OPEN_ACK:
			glink_advance(length);
			if (msg.param1 == GLINK_US) {
				glink.acknowledged = true;
			}
			break;
		case GLINK_INTENT:
			for (uint32_t i = 0; i < msg.param2 && msg.param1 == glink.their_channel; i++) {
				glink_peek(words, 8 + 8 * i, 8);
				for (unsigned n = 0; n < 64; n++) {
					if (!glink.their_intents[n].there || glink.their_intents[n].id == words[1]) {
						glink.their_intents[n].there = true;
						glink.their_intents[n].in_use = false;
						glink.their_intents[n].size = words[0];
						glink.their_intents[n].id = words[1];
						break;
					}
				}
			}
			glink_advance(length);
			break;
		case GLINK_DONE:
		case GLINK_DONE_REUSE:
			for (unsigned n = 0; n < 64; n++) {
				if (glink.their_intents[n].there && glink.their_intents[n].id == msg.param2) {
					glink.their_intents[n].in_use = false;
					glink.their_intents[n].there = msg.command == GLINK_DONE_REUSE;
				}
			}
			glink_advance(length);
			break;
		case GLINK_INTENT_REQUEST:
			glink_advance(length);
			if (msg.param1 == glink.their_channel) {
				glink_say(GLINK_INTENT_REQUEST_ACK, GLINK_US, glink_offer(msg.param2), NULL, 0);
			}
			break;
		case GLINK_INTENT_REQUEST_ACK:
			glink_advance(length);
			glink.request_answered = true;
			glink.request_granted = msg.param2 != 0;
			break;
		case GLINK_DATA:
		case GLINK_DATA_MORE: {
			uint32_t intent = msg.param2 - 1;

			if (msg.param1 != glink.their_channel || intent >= glink.our_intent_count ||
			    words[0] > glink.our_intents[intent].size - glink.our_intents[intent].fill) {
				glink_advance(length);
				break;
			}
			glink_peek(glink.our_intents[intent].data + glink.our_intents[intent].fill, 16, words[0]);
			glink.our_intents[intent].fill += words[0];
			glink_advance(length);
			if (words[1] == 0) {
				struct glink_packet *pkt = kalloc_data(sizeof(*pkt) + glink.our_intents[intent].fill, Z_WAITOK);

				if (pkt != NULL) {
					pkt->next = NULL;
					pkt->length = glink.our_intents[intent].fill;
					memcpy(pkt->data, glink.our_intents[intent].data, pkt->length);
					if (glink.last != NULL) {
						glink.last->next = pkt;
					} else {
						glink.first = pkt;
					}
					glink.last = pkt;
				}
				glink.our_intents[intent].fill = 0;
				glink_say(GLINK_DONE_REUSE, GLINK_US, msg.param2, NULL, 0);
			}
			break;
		}
		case GLINK_READ_NOTIFY:
			glink_advance(length);
			apcs_ring(APCS_BIT_GLINK);
			break;
		case GLINK_CLOSE:
			glink_advance(length);
			glink_say(GLINK_CLOSE_ACK, msg.param1, 0, NULL, 0);
			if (msg.param1 == glink.their_channel) {
				glink.open = false;
				glink.their_channel = 0;
			}
			break;
		default:
			glink_advance(length);
			break;
		}
		if (glink.their_channel != 0 && glink.acknowledged && !glink.open) {
			glink.open = true;
			printf("citrus-modem: glink \"%s\" open (ours %u, theirs %u)\n",
			    GLINK_CHANNEL, GLINK_US, glink.their_channel);
			for (unsigned i = 0; i < 3; i++) {
				for (unsigned n = 0; n < intents[i].count; n++) {
					glink_offer(intents[i].size);
				}
			}
		}
	}
}

static int
glink_send(const void *data, uint32_t length)
{
	struct {
		struct glink_message message;
		uint32_t length, remaining;
	} hdr = { { GLINK_DATA, GLINK_US, 0 }, length, 0 };
	uint64_t limit = now_us() + 5000000ull;
	int found = -1;

	lck_mtx_lock(&glink_lock);
	while (glink.up && glink.open && now_us() < limit) {
		glink_pump();
		for (unsigned n = 0; n < 64; n++) {
			if (glink.their_intents[n].there && !glink.their_intents[n].in_use &&
			    glink.their_intents[n].size >= length) {
				found = (int)n;
				break;
			}
		}
		if (found >= 0 && glink_room() >= ((length + sizeof(hdr) + 7) & ~7u)) {
			break;
		}
		found = -1;
		lck_mtx_unlock(&glink_lock);
		sleep_ms(1);
		lck_mtx_lock(&glink_lock);
	}
	if (found < 0 || !glink.up || !glink.open) {
		lck_mtx_unlock(&glink_lock);
		return ETIMEDOUT;
	}
	hdr.message.param2 = glink.their_intents[found].id;
	glink.their_intents[found].in_use = true;
	glink_put(&hdr, sizeof(hdr), data, length);
	lck_mtx_unlock(&glink_lock);
	return 0;
}

static int
qrtr_out_packet(uint32_t type, uint32_t from_port, uint32_t to_node, uint32_t to_port, const void *data, uint32_t length)
{
	uint32_t padded = (length + 3) & ~3u;
	struct qrtr_header *pkt;
	int err;

	if (length == 0 || length > REDWOOD_QRTR_MAX) {
		return EMSGSIZE;
	}
	pkt = kalloc_data(sizeof(*pkt) + padded, Z_WAITOK | Z_ZERO);
	if (pkt == NULL) {
		return ENOMEM;
	}
	pkt->version = 1;
	pkt->type = type;
	pkt->from_node = QRTR_US;
	pkt->from_port = from_port;
	pkt->size = length;
	pkt->to_node = to_node;
	pkt->to_port = to_port;
	memcpy(pkt + 1, data, length);
	err = glink_send(pkt, (uint32_t)sizeof(*pkt) + padded);
	kfree_data(pkt, sizeof(*pkt) + padded);
	return err;
}

static void
qrtr_tell(uint32_t service, uint32_t instance, uint32_t node, uint32_t port, bool arrived)
{
	for (unsigned p = 0; p < 16; p++) {
		for (unsigned l = 0; l < 4; l++) {
			redwood_qrtr_server_t srv = NULL;
			void *ctx;

			lck_mtx_lock(&qrtr_lock);
			if (qrtr_ports[p].number != 0 && qrtr_ports[p].lookups[l].asked && !qrtr_ports[p].lookups[l].fresh &&
			    qrtr_ports[p].lookups[l].service == service &&
			    (qrtr_ports[p].lookups[l].instance == 0 || qrtr_ports[p].lookups[l].instance == instance)) {
				srv = qrtr_ports[p].server;
			}
			ctx = qrtr_ports[p].context;
			lck_mtx_unlock(&qrtr_lock);
			if (srv != NULL) {
				srv(ctx, arrived, service, instance & 0xff, instance >> 8, node, port);
			}
		}
	}
}

static void
qrtr_input(const uint8_t *data, uint32_t length)
{
	struct qrtr_header hdr;
	redwood_qrtr_receive_t recv_fn = NULL;
	void *ctx = NULL;
	uint32_t at;

	if (length >= sizeof(hdr) && data[0] == 1) {
		memcpy(&hdr, data, sizeof(hdr));
		at = sizeof(hdr);
	} else if (length >= 16 && data[0] == 3) {
		bzero(&hdr, sizeof(hdr));
		hdr.type = data[1];
		hdr.confirm = data[2] & 1;
		memcpy(&hdr.size, data + 4, 4);
		hdr.from_node = (uint32_t)(data[8] | (data[9] << 8));
		hdr.from_port = (uint32_t)(data[10] | (data[11] << 8));
		hdr.to_node = (uint32_t)(data[12] | (data[13] << 8));
		hdr.to_port = (uint32_t)(data[14] | (data[15] << 8));
		if (hdr.from_port == 0xfffe) hdr.from_port = QRTR_CONTROL;
		if (hdr.to_port == 0xfffe) hdr.to_port = QRTR_CONTROL;
		at = 16 + data[3];
	} else {
		return;
	}
	if (hdr.size == 0 || at + hdr.size > length) {
		return;
	}
	if (qrtr_peer == 0) {
		qrtr_peer = hdr.from_node;
	}
	if (hdr.type == QRTR_RESUME_TX) {
		return;
	}
	if (hdr.confirm) {
		struct qrtr_control resume = { .command = QRTR_RESUME_TX, .words = { hdr.to_node, hdr.to_port } };

		qrtr_out_packet(QRTR_RESUME_TX, hdr.to_port, hdr.from_node, hdr.from_port, &resume, sizeof(resume));
	}
	if (hdr.to_port == QRTR_CONTROL) {
		struct qrtr_control ctrl = { 0 };

		memcpy(&ctrl, data + at, hdr.size < sizeof(ctrl) ? hdr.size : sizeof(ctrl));
		if (ctrl.command == QRTR_HELLO && qrtr_hellos++ == 0) {
			struct qrtr_control hello = { .command = QRTR_HELLO };

			qrtr_out_packet(QRTR_HELLO, QRTR_CONTROL, hdr.from_node, QRTR_CONTROL, &hello, sizeof(hello));
			printf("citrus-modem: qrtr: HELLO node %u\n", hdr.from_node);
		} else if (ctrl.command == QRTR_NEW_SERVER) {
			int found = -1;

			lck_mtx_lock(&qrtr_lock);
			for (unsigned i = 0; i < 64; i++) {
				if (qrtr_servers[i].there && qrtr_servers[i].node == ctrl.words[2] &&
				    qrtr_servers[i].port == ctrl.words[3]) {
					found = (int)i;
					break;
				}
				if (!qrtr_servers[i].there && found < 0) {
					found = (int)i;
				}
			}
			if (found >= 0) {
				qrtr_servers[found].there = true;
				qrtr_servers[found].service = ctrl.words[0];
				qrtr_servers[found].instance = ctrl.words[1];
				qrtr_servers[found].node = ctrl.words[2];
				qrtr_servers[found].port = ctrl.words[3];
			}
			lck_mtx_unlock(&qrtr_lock);
			printf("citrus-modem: qrtr: service %u (%#x) ver %u inst %u at node %u port %u\n",
			    ctrl.words[0], ctrl.words[0], ctrl.words[1] & 0xff, ctrl.words[1] >> 8,
			    ctrl.words[2], ctrl.words[3]);
			qrtr_tell(ctrl.words[0], ctrl.words[1], ctrl.words[2], ctrl.words[3], true);
		}
		return;
	}
	lck_mtx_lock(&qrtr_lock);
	for (unsigned p = 0; p < 16; p++) {
		if (qrtr_ports[p].number == hdr.to_port && hdr.type == QRTR_DATA) {
			recv_fn = qrtr_ports[p].receive;
			ctx = qrtr_ports[p].context;
			break;
		}
	}
	lck_mtx_unlock(&qrtr_lock);
	if (recv_fn != NULL) {
		recv_fn(ctx, hdr.from_node, hdr.from_port, data + at, hdr.size);
	}
}

static void
qrtr_fresh(void)
{
	for (unsigned p = 0; p < 16; p++) {
		for (unsigned l = 0; l < 4; l++) {
			redwood_qrtr_server_t srv;
			uint32_t svc, inst;
			void *ctx;

			lck_mtx_lock(&qrtr_lock);
			if (qrtr_ports[p].number == 0 || !qrtr_ports[p].lookups[l].fresh) {
				lck_mtx_unlock(&qrtr_lock);
				continue;
			}
			qrtr_ports[p].lookups[l].fresh = false;
			srv = qrtr_ports[p].server;
			svc = qrtr_ports[p].lookups[l].service;
			inst = qrtr_ports[p].lookups[l].instance;
			ctx = qrtr_ports[p].context;
			lck_mtx_unlock(&qrtr_lock);
			for (unsigned i = 0; i < 64 && srv != NULL; i++) {
				if (qrtr_servers[i].there && qrtr_servers[i].service == svc &&
				    (inst == 0 || qrtr_servers[i].instance == inst)) {
					srv(ctx, true, svc, qrtr_servers[i].instance & 0xff,
					    qrtr_servers[i].instance >> 8, qrtr_servers[i].node, qrtr_servers[i].port);
				}
			}
		}
	}
}

static struct redwood_qrtr_port *
citrus_qrtr_open(redwood_qrtr_receive_t receive, redwood_qrtr_server_t server, void *context)
{
	struct redwood_qrtr_port *port = NULL;

	lck_mtx_lock(&qrtr_lock);
	for (unsigned p = 0; p < 16; p++) {
		if (qrtr_ports[p].number == 0) {
			port = (struct redwood_qrtr_port *)&qrtr_ports[p];
			bzero(&qrtr_ports[p], sizeof(qrtr_ports[p]));
			qrtr_ports[p].number = qrtr_next_port++;
			qrtr_ports[p].receive = receive;
			qrtr_ports[p].server = server;
			qrtr_ports[p].context = context;
			break;
		}
	}
	lck_mtx_unlock(&qrtr_lock);
	return port;
}

static int
citrus_qrtr_send(struct redwood_qrtr_port *port, uint32_t node, uint32_t to_port, const void *data, size_t length)
{
	struct citrus_qrtr_port *p = (struct citrus_qrtr_port *)port;

	if (p == NULL || p->number == 0 || length > REDWOOD_QRTR_MAX) {
		return EINVAL;
	}
	return qrtr_out_packet(QRTR_DATA, p->number, node, to_port, data, (uint32_t)length);
}

static int
citrus_qrtr_lookup(struct redwood_qrtr_port *port, uint32_t service, uint32_t version, uint32_t instance)
{
	struct citrus_qrtr_port *p = (struct citrus_qrtr_port *)port;
	int err = ENOSPC;

	lck_mtx_lock(&qrtr_lock);
	for (unsigned l = 0; l < 4 && p != NULL && p->number != 0; l++) {
		if (!p->lookups[l].asked) {
			p->lookups[l].service = service;
			p->lookups[l].instance = instance != 0 ? ((version & 0xff) | (instance << 8)) : 0;
			p->lookups[l].asked = true;
			p->lookups[l].fresh = true;
			err = 0;
			break;
		}
	}
	lck_mtx_unlock(&qrtr_lock);
	return err;
}

static void
citrus_qrtr_close(struct redwood_qrtr_port *port)
{
	struct citrus_qrtr_port *p = (struct citrus_qrtr_port *)port;
	bool outside = current_thread() != link_thread_is;
	uint32_t num;

	if (p == NULL || p->number == 0) {
		return;
	}
	if (outside) lck_mtx_lock(&qrtr_calling);
	lck_mtx_lock(&qrtr_lock);
	num = p->number;
	p->number = 0;
	lck_mtx_unlock(&qrtr_lock);
	if (outside) lck_mtx_unlock(&qrtr_calling);
	if (qrtr_peer != 0 && num != 0) {
		struct qrtr_control gone = { .command = QRTR_DEL_CLIENT, .words = { QRTR_US, num } };

		qrtr_out_packet(QRTR_DEL_CLIENT, num, qrtr_peer, QRTR_CONTROL, &gone, sizeof(gone));
	}
}

static const struct redwood_qrtr_ops citrus_qrtr_ops = {
	.open = citrus_qrtr_open,
	.send = citrus_qrtr_send,
	.lookup = citrus_qrtr_lookup,
	.close = citrus_qrtr_close,
};

static void
link_thread(__unused void *param, __unused wait_result_t res)
{
	link_thread_is = current_thread();
	while (link_wanted) {
		struct glink_packet *head = NULL;

		lck_mtx_lock(&glink_lock);
		glink_pump();
		head = glink.first;
		glink.first = glink.last = NULL;
		lck_mtx_unlock(&glink_lock);
		while (head != NULL) {
			struct glink_packet *next = head->next;

			lck_mtx_lock(&qrtr_calling);
			qrtr_input(head->data, head->length);
			lck_mtx_unlock(&qrtr_calling);
			kfree_data(head, sizeof(*head) + head->length);
			head = next;
		}
		lck_mtx_lock(&qrtr_calling);
		qrtr_fresh();
		lck_mtx_unlock(&qrtr_calling);
		sleep_ms(1);
	}
	link_runs = false;
	thread_terminate(current_thread());
}

/* ---- Bring-up & shutdown sequence -------------------------------------------------------------------- */

static void
survey_smem(void)
{
	static struct smem_item found[256];
	uint32_t cl = 0, sz = 0, part;
	struct smp2p words;

	part = smem_partition(SMEM_AP, SMEM_MODEM, &cl, &sz);
	printf("citrus-modem: SMEM %#lx: AP-Modem partition %#x (size %#x, cacheline %u)\n",
	    SMEM_PHYS, part, sz, cl);
	if (part != 0) {
		unsigned count = smem_items(part, cl, found, 256);

		printf("citrus-modem:   %u items in AP-Modem partition\n", count);
	}
	if (modem_words(&words)) {
		printf("citrus-modem:   their SMP2P item %u present (slave-kernel=%#x)\n",
		    ITEM_SMP2P_THEIRS, modem_state(&words));
	}
}

static bool
modem_shutdown(const char *why)
{
	uint64_t ans = ~0ull;
	int32_t res;

	printf("citrus-modem: %s: stopping modem\n", why);
	if (!leaving) {
		link_wanted = false;
		for (unsigned i = 0; i < 200 && link_runs; i++) {
			sleep_ms(5);
		}
	}
	stopped_by_word = modem_ask_to_stop(leaving ? 1000 : 5000);
	res = scm_call("PAS_SHUTDOWN", SCM_PAS_SHUTDOWN, SCM_ONE_VALUE, PAS_MODEM, 0, 0, &ans);
	if (res != 0 || ans != 0) {
		printf("citrus-modem: PAS_SHUTDOWN failed (%d, %#llx)\n", res, ans);
		return false;
	}
	modem_started = false;
	printf("citrus-modem: modem shut down (stop_ack=%d)\n", stopped_by_word);
	return true;
}

static bool
modem_start_pas(void)
{
	struct smp2p words, last;
	vm_offset_t page = 0;
	uint64_t ans = ~0ull, began, limit;
	int32_t res;
	bool have, ready = false;

	if (!load_modem_firmware()) {
		return false;
	}
	if (modem_words(&words)) {
		if (!modem_shutdown("leftover modem running")) {
			return false;
		}
		if (!stopped_by_word && !allow_again) {
			printf("citrus-modem: aborted restart without stop_ack (pass citrus_modem_again=1 to force)\n");
			return false;
		}
	}
	if (kmem_alloc(kernel_map, &page, PAGE_SIZE, KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		return false;
	}
	memcpy((void *)page, image.header, image.header_size);
	for (vm_offset_t line = page; line < page + PAGE_SIZE; line += 64) {
		__asm__ volatile ("dc civac, %0" : : "r" (line));
	}
	settle();
	res = scm_call("PAS_INIT_IMAGE", SCM_PAS_INIT_IMAGE, SCM_VALUE_AND_BUFFER, PAS_MODEM, kvtophys(page), 0, &ans);
	if (res != 0 || ans != 0) {
		printf("citrus-modem: PAS_INIT_IMAGE rejected (%d, %#llx)\n", res, ans);
		return false;
	}
	res = scm_call("PAS_MEM_SETUP", SCM_PAS_MEM_SETUP, SCM_THREE_VALUES, PAS_MODEM, MODEM_MEMORY, image.total_size, &ans);
	if (res != 0 || ans != 0) {
		printf("citrus-modem: PAS_MEM_SETUP rejected (%d, %#llx)\n", res, ans);
		return false;
	}
	if (!write_modem_segments()) {
		return false;
	}
	if (!our_item_prepare()) {
		return false;
	}
	glink_reset();
	bzero(&last, sizeof(last));
	have = modem_words(&last);
	lck_mtx_lock(&modem_lock);
	res = scm_call("PAS_AUTH_AND_RESET", SCM_PAS_AUTH_AND_RESET, SCM_ONE_VALUE, PAS_MODEM, 0, 0, &ans);
	if (res != 0 || ans != 0) {
		lck_mtx_unlock(&modem_lock);
		printf("citrus-modem: PAS_AUTH_AND_RESET failed (%d, %#llx)\n", res, ans);
		return false;
	}
	modem_started = true;
	lck_mtx_unlock(&modem_lock);

	began = now_us();
	limit = began + (uint64_t)wait_s * 1000000ull;
	while (now_us() < limit && modem_started) {
		if (modem_words(&words) && (!have || memcmp(&words, &last, sizeof(words)) != 0)) {
			uint32_t st = modem_state(&words);

			last = words;
			have = true;
			smp2p_ack_restart(&words);
			if ((st & MODEM_READY) && !ready) {
				ready = true;
				printf("citrus-modem: MPSS READY (slave-kernel=%#x) in %llu ms\n",
				    st, (now_us() - began) / 1000);
				break;
			}
			if (st & MODEM_FATAL) {
				printf("citrus-modem: MPSS FATAL (slave-kernel=%#x)\n", st);
				show_crash_reason();
				return false;
			}
		}
		sleep_us(200);
	}
	if (!ready) {
		printf("citrus-modem: timed out waiting for MPSS err-ready (%u s)\n", wait_s);
	}
	return ready;
}

static bool
modem_start_link(void)
{
	thread_t th;

	if (!glink_find()) {
		printf("citrus-modem: GLINK descriptors (items 478-480) not present in SMEM\n");
		return false;
	}
	bzero(&glink.their_intents, sizeof(glink.their_intents));
	glink.up = true;
	glink.broken = false;
	glink.agreed = glink.asked = glink.acknowledged = glink.open = false;
	glink.their_channel = 0;
	glink.features = GLINK_INTENT_REUSE;
	glink_say(GLINK_VERSION, GLINK_VERSION_1, glink.features, NULL, 0);
	link_wanted = link_runs = true;
	if (kernel_thread_start(link_thread, NULL, &th) != KERN_SUCCESS) {
		link_wanted = link_runs = false;
		return false;
	}
	thread_deallocate(th);
	redwood_qmi_set_transport(&citrus_qrtr_ops);
	printf("citrus-modem: GLINK/QRTR listener started (listening %u s, keep=%u)\n", listen_s, keep_up);
	return true;
}

static void
modem_thread(__unused void *param, __unused wait_result_t res)
{
	for (unsigned w = 0; w < 300 && rootvnode == NULLVP; w++) {
		sleep_ms(200);
	}
	survey_smem();
	if (level >= 2 && modem_start_pas() && level >= 3) {
		if (modem_start_link() && !keep_up) {
			sleep_ms(listen_s * 1000);
			if (!dirty_stop && modem_started) {
				modem_shutdown("listen window ended");
			}
		}
	} else if (level == 2 && modem_started && !keep_up) {
		sleep_ms(2000);
		if (!dirty_stop) {
			modem_shutdown("level 2 test ended");
		}
	}
	{
		uint32_t ret = 0;

		if (PE_parse_boot_argn("citrus_modem_return", &ret, sizeof(ret)) && ret) {
			loader_return();
		}
	}
	thread_terminate(current_thread());
}

void
citrus_modem_init(void)
{
	thread_t th;

	if (!PE_parse_boot_argn("citrus_modem", &level, sizeof(level)) || level == 0) {
		return;
	}
	if (pe_arm_get_soc_base_phys() != CITRUS_SOC_BASE) {
		printf("citrus-modem: citrus_modem=%u ignored (not citrus SoC)\n", level);
		return;
	}
	PE_parse_boot_argn("citrus_modem_wait", &wait_s, sizeof(wait_s));
	PE_parse_boot_argn("citrus_modem_listen", &listen_s, sizeof(listen_s));
	if (listen_s > 86400) listen_s = 86400;
	PE_parse_boot_argn("citrus_modem_pause", &pause_ms, sizeof(pause_ms));
	PE_parse_boot_argn("citrus_modem_keep", &keep_up, sizeof(keep_up));
	PE_parse_boot_argn("citrus_modem_again", &allow_again, sizeof(allow_again));
	PE_parse_boot_argn("citrus_modem_dirty", &dirty_stop, sizeof(dirty_stop));
	if (kernel_thread_start(modem_thread, NULL, &th) == KERN_SUCCESS) {
		thread_deallocate(th);
		printf("citrus-modem: started bring-up thread (level=%u)\n", level);
	}
}

void
citrus_modem_stop(void)
{
	if (!modem_started || dirty_stop) {
		return;
	}
	lck_mtx_lock(&modem_lock);
	if (modem_started) {
		modem_shutdown("kernel stopping");
	}
	lck_mtx_unlock(&modem_lock);
}

void
citrus_modem_quiesce(void)
{
	if (!modem_started || dirty_stop) {
		return;
	}
	leaving = true;
	modem_shutdown("returning to loader");
}
