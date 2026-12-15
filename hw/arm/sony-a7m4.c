/*
 * Sony ILCE-7M4 (A7 IV, CXD90057 / BIONZ XR) AP machine and board peripherals.
 *
 * Included at the end of hw/arm/sony-a6700.c (via patches/a6700-a7m4-hooks.patch)
 * so that upstream-a6700/ stays verbatim upstream (AlphaPrism-dev/emulators c9ac65c)
 * while all A7 IV AP-side logic lives in this file:
 *   - sony-a7m4 machine subtype (4 GiB default RAM, parent sony-a6700)
 *   - SCU 0xF1388F50/F5C/F60 upm.ko DFS handshake hook
 *   - Live scanout console blit after frame file limit
 *   - Generic PCIe DMA cp-link copier (cp-link-generic) for A7 IV ring geometry
 *   - SDIO Wi-Fi host stand-in (sdio-host, 0xF10D8000, SPI 178)
 *   - DesignWare I2C0/I2C1 (dw-i2c, 0xF1012000/0xF1013000, SPI 216/217) + I2C probe
 *   - AP pbl_tpu rear dial counter (jog ch 4, 0xF100B000)
 *   - A7 IV Backup.bin map A joystick keys + runtime HMP `key` property
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* ---- SCU DFS handshake (upm.ko 0xabf0) ---- */
static void a7m4_scu_write_hook(A6700Regs *s, hwaddr word, uint32_t v, bool is_default)
{
    if (is_default) {
        /* a7m4: 0xF1388F5C is the upm.ko DFS request word (plain register). */
        if (s->base == 0xF1388000ULL && word == 0xF5C) {
            s->r[word >> 2] = v;
        }
        return;
    }
    /*
     * a7m4 M4 [O]: SCU group 0xF1388F50 is the upm.ko DFS handshake (upm.ko 0xabf0):
     * DATA <- 0x101, poll 0xF1388F60 bit 8 clear, request word -> +0xF5C, CLR <- 1
     * (DATA 0x100), then UPM_DFS (SCHED_FIFO) loops until (DATA & 0x101) == 1.
     * [A] The sequencer is not modelled: the CLR completes the switch at once
     * (bit 0 set, bit 8 cleared). Without it UPM_DFS spins forever, its queue
     * 0x809208FD fills and the pcie-if receive / AppFw senders block behind it.
     * The request word +0xF5C is mode | wait << 8; +0xF60 is the clock status
     * (k_upm_dfs_trial_get_ck_status, bit 8 busy). The upm.ko DFS poll timer
     * (upm 0x21388) re-arms until the status equals the requested mode, so the
     * completion also reports the new mode there; left 0 the timer storms utimer.
     */
    if (s->setclr && s->base == 0xF1388000ULL && word == 0xF58 && (v & 1)) {
        s->r[0xF50 >> 2] = (s->r[0xF50 >> 2] & ~0x100u) | 1u;
        s->r[0xF60 >> 2] = s->r[0xF5C >> 2] & 0xFFu;
    }
}

/* ---- Live OSD scanout console blit past max_frames ---- */
static void a7m4_scanout_console_blit(A6700Scanout *tap, unsigned idx)
{
    /* a7m4 M3: keep the console live after the file limit (viewer only). */
    if (tap->console && tap->con) {
        g_autofree uint8_t *buf = g_try_malloc(tap->surf[idx].bytes);

        if (buf && a6700_scanout_read(tap, &tap->surf[idx], buf)) {
            a6700_scanout_blit(tap, &tap->surf[idx], buf);
        }
    }
}

/*
 * ---- Generic PCIe DMA cp-link copier (cp-link-generic=on, default off) ----
 * The ILCE-7M4 pcie-if uses a different ring geometry (64-byte slots, u64 tail/flag
 * at +0xFFF0/+0xFFE0 of 0x10000 pages, AP 0x4_04C00000, CP 0x04C80000) than the a6700
 * shapes the base route accepts. In this mode every bank-A list entry is copied from
 * AP DRAM to the CP as CP_DRAM WRITE frames, and a bank-B entry is pulled from the CP
 * with READ_REQ CP_DRAM chunks; the done bit is raised after the last byte. Inbound
 * WRITE space AP and READ_REQ space AP_DRAM are served for any AP DRAM address.
 */
#define A7M4_GEN_LIST_MAX 16
#define A7M4_GEN_WCHUNK   0xF00U
#define A7M4_GEN_RCHUNK   (A6700_LINK_MAX_PAYLOAD - 8U)

static bool a7m4_link_generic;
static struct {
    bool used;
    unsigned q;
    uint32_t id, len, off;
    uint64_t pa, dst;
    unsigned issues[2], aborts;
} a7m4_gen;

static bool a7m4_link_generic_enabled(void)
{
    return a7m4_link_generic;
}

static bool a7m4_link_generic_get(Object *obj, Error **errp)
{
    return a7m4_link_generic;
}

static void a7m4_link_generic_set(Object *obj, bool v, Error **errp)
{
    a7m4_link_generic = v;
}

static bool a7m4_gen_cp_pa(uint64_t a, uint32_t len, uint64_t *pa)
{
    /* the PCIe windows (0, 0x4_, 0x8_ prefixes) all land in the 32-bit CP space */
    *pa = a & 0xFFFFFFFFULL;
    return len <= 0x40000000U && *pa + len <= 0x100000000ULL;
}

static bool a7m4_gen_read_req(A6700Pciedma *s)
{
    A6700LinkBackend *link = s->link;

    a7m4_gen.id = ++s->link_read_id;
    return link->ops->read_req(link->opaque, a7m4_gen.id,
                               A6700_LINK_SPACE_CP_DRAM,
                               a7m4_gen.pa + a7m4_gen.off,
                               MIN(a7m4_gen.len - a7m4_gen.off,
                                   A7M4_GEN_RCHUNK));
}

static bool a7m4_link_apply_write(A6700LinkChardev *l, A6700CpStub *stub,
                                  unsigned n, const uint64_t *pa,
                                  const uint32_t *len, const uint8_t *data)
{
    unsigned i;

    for (i = 0; i < n; i++) {
        if (!a6700_cp_ap_ram(stub, pa[i], len[i])) {
            a6700_link_fail(l, "generic WRITE is outside AP DRAM");
            return false;
        }
    }
    for (i = 0; i < n; i++) {
        address_space_rw(&address_space_memory, pa[i],
                         MEMTXATTRS_UNSPECIFIED, (void *)data, len[i], true);
        data += len[i];
    }
    l->writes_in++;
    if (l->writes_in <= 32 || l->writes_in % 256 == 0) {
        error_printf("a7m4-cp-link: generic WRITE #%u space AP PA 0x%" PRIx64
                     " len %u (parts %u)\n", l->writes_in, pa[0], len[0], n);
    }
    return true;
}

static bool a7m4_link_handle_read_req(A6700LinkChardev *l, A6700CpStub *stub,
                                      const uint8_t *p, size_t plen)
{
    uint8_t body[8 + A6700_LINK_MAX_PAYLOAD];
    uint32_t id, len;
    uint64_t pa;

    if (!a7m4_link_generic || plen != A6700_LINK_READ_REQ_SIZE ||
        p[4] != A6700_LINK_SPACE_AP_DRAM) {
        return false;
    }
    id = ldl_le_p(p);
    pa = ldq_le_p(p + 8);
    len = ldl_le_p(p + 16);
    stl_le_p(body, id);
    if (len == 0 || len > A6700_LINK_MAX_PAYLOAD - 8 ||
        !a6700_cp_ap_ram(stub, pa, len)) {
        stw_le_p(body + 4, 1);
        stw_le_p(body + 6, 0);
        error_printf("a7m4-cp-link: READ_REQ id %u AP_DRAM 0x%" PRIx64
                     " len 0x%x refused\n", id, pa, len);
        a6700_link_send(l, A6700_LINK_F_READ_RESP, body, 8);
        return true;
    }
    address_space_rw(&address_space_memory, pa, MEMTXATTRS_UNSPECIFIED,
                     body + 8, len, false);
    stw_le_p(body + 4, 0);
    stw_le_p(body + 6, len);
    a6700_link_send(l, A6700_LINK_F_READ_RESP, body, 8 + len);
    return true;
}

static bool a7m4_pciedma_generic_issue(A6700Pciedma *s, unsigned bank,
                                       uint32_t q, hwaddr base, uint32_t cmd)
{
    A6700LinkBackend *link = s->link;
    uint64_t list = a6700_pciedma_reg64(s, base + 0x1C);
    uint32_t kind[A7M4_GEN_LIST_MAX], len[A7M4_GEN_LIST_MAX];
    uint64_t src[A7M4_GEN_LIST_MAX], dst[A7M4_GEN_LIST_MAX];
    uint8_t buf[A7M4_GEN_WCHUNK];
    const char *why = NULL;
    unsigned n, i;

    a7m4_gen.issues[bank]++;
    if (cmd != A6700_PCIEDMA_CMD_LIST) {
        why = "not a list command";
        goto abort;
    }
    for (n = 0; n < A7M4_GEN_LIST_MAX; n++) {
        uint64_t e = list + (uint64_t)n * A6700_PCIEDMA_LIST_ENTRY;

        if (!a6700_pciedma_in_ram(s, e, A6700_PCIEDMA_LIST_ENTRY)) {
            why = "list outside AP DRAM";
            goto abort;
        }
        kind[n] = a6700_pciedma_ld32(e);
        len[n] = a6700_pciedma_ld32(e + 4);
        src[n] = a6700_pciedma_ld64(e + 8);
        dst[n] = a6700_pciedma_ld64(e + 0x10);
        if (kind[n] == A6700_PCIEDMA_KIND_END) {
            break;
        }
    }
    if (n == 0 || n == A7M4_GEN_LIST_MAX) {
        why = "empty or unterminated list";
        goto abort;
    }
    if (a7m4_gen.issues[bank] <= 24 || a7m4_gen.issues[bank] % 500 == 0) {
        error_printf("a7m4-pciedma: generic issue #%u bank %c q=%u:",
                     a7m4_gen.issues[bank], bank ? 'B' : 'A', q);
        for (i = 0; i < n; i++) {
            error_printf(" [kind %u len 0x%x src 0x%" PRIx64 " dst 0x%" PRIx64
                         "]", kind[i], len[i], src[i], dst[i]);
        }
        error_printf("\n");
    }
    for (i = 0; i < n; i++) {
        uint64_t pa;
        uint32_t off;

        if (len[i] == 0) {
            continue;
        }
        if (bank == 1) {
            if (i != n - 1 || a7m4_gen.used ||
                !a7m4_gen_cp_pa(src[i], len[i], &pa) ||
                !a6700_pciedma_in_ram(s, dst[i], len[i])) {
                why = "bank B entry: not last, busy, src not CP or dst not AP DRAM";
                goto abort;
            }
            a7m4_gen.used = true;
            a7m4_gen.q = q;
            a7m4_gen.pa = pa;
            a7m4_gen.dst = dst[i];
            a7m4_gen.len = len[i];
            a7m4_gen.off = 0;
            if (!a7m4_gen_read_req(s)) {
                a7m4_gen.used = false;
                why = "READ_REQ refused";
                goto abort;
            }
            s->pull_defer_issue = true;     /* done bit after the last chunk */
            return true;
        }
        if (!a6700_pciedma_in_ram(s, src[i], len[i]) ||
            !a7m4_gen_cp_pa(dst[i], len[i], &pa)) {
            why = "bank A entry: src not AP DRAM or dst not CP";
            goto abort;
        }
        for (off = 0; off < len[i]; off += A7M4_GEN_WCHUNK) {
            uint32_t c = MIN(A7M4_GEN_WCHUNK, len[i] - off);

            address_space_rw(&address_space_memory, src[i] + off,
                             MEMTXATTRS_UNSPECIFIED, buf, c, false);
            if (!link->ops->write(link->opaque, A6700_LINK_SPACE_CP_DRAM,
                                  pa + off, c, buf) ||
                !link->ops->flush(link->opaque)) {
                why = "WRITE refused by the link";
                goto abort;
            }
        }
    }
    return true;

abort:
    a7m4_gen.aborts++;
    error_printf("a7m4-pciedma: generic bank %c q=%u cmd=0x%x ABORT: %s "
                 "(abort %u)\n", bank ? 'B' : 'A', q, cmd, why, a7m4_gen.aborts);
    return false;
}

static void a7m4_pciedma_generic_resp(A6700Pciedma *s, uint32_t id,
                                      uint16_t status, const uint8_t *data,
                                      size_t len)
{
    unsigned q;

    if (!a7m4_gen.used || id != a7m4_gen.id) {
        error_printf("a7m4-pciedma: READ_RESP id %u matches no pull; ignored\n",
                     id);
        return;
    }
    q = a7m4_gen.q;
    if (status != 0 ||
        len != MIN(a7m4_gen.len - a7m4_gen.off, A7M4_GEN_RCHUNK)) {
        a7m4_gen.used = false;
        error_printf("a7m4-pciedma: READ_RESP id %u refused (status %u "
                     "len %zu); error bit %u\n", id, status, len, 16 + q);
        a6700_pciedma_complete(s, 1, BIT(16 + q));
        return;
    }
    address_space_rw(&address_space_memory, a7m4_gen.dst + a7m4_gen.off,
                     MEMTXATTRS_UNSPECIFIED, (void *)data, len, true);
    a7m4_gen.off += len;
    if (a7m4_gen.off < a7m4_gen.len) {
        if (!a7m4_gen_read_req(s)) {
            a7m4_gen.used = false;
            a6700_pciedma_complete(s, 1, BIT(16 + q));
        }
        return;
    }
    a7m4_gen.used = false;
    a6700_pciedma_complete(s, 1, BIT(q));
}

/* ---- Diagnostic I2C probe slave (dw-i2c-probe=on) ---- */
#define TYPE_A7M4_I2C_PROBE "a7m4-i2c-probe"
OBJECT_DECLARE_SIMPLE_TYPE(A7m4I2cProbe, A7M4_I2C_PROBE)
struct A7m4I2cProbe {
    I2CSlave parent_obj;
    uint8_t bus;
    unsigned seen;
};

static int a7m4_i2c_probe_event(I2CSlave *i2c, enum i2c_event event)
{
    A7m4I2cProbe *p = A7M4_I2C_PROBE(i2c);

    if ((event == I2C_START_SEND || event == I2C_START_RECV) && p->seen++ < 8) {
        error_printf("a7m4-i2c-probe: i2c%u addr 0x%02x %s (#%u) -> NACK\n",
                     p->bus, i2c->address,
                     event == I2C_START_SEND ? "write" : "read", p->seen);
    }
    return -1;
}

static void a7m4_i2c_probe_class_init(ObjectClass *oc, const void *data)
{
    I2C_SLAVE_CLASS(oc)->event = a7m4_i2c_probe_event;
}

static const TypeInfo a7m4_i2c_probe_info = {
    .name = TYPE_A7M4_I2C_PROBE,
    .parent = TYPE_I2C_SLAVE,
    .instance_size = sizeof(A7m4I2cProbe),
    .class_init = a7m4_i2c_probe_class_init,
};

/* ---- A7 IV board options & AP peripherals ---- */
static bool a7m4_sdio_host;
static bool a7m4_dw_i2c;
static bool a7m4_dw_i2c_probe;
static DeviceState *a7m4_dw_i2c_dev[2];
static A6700Regs *a7m4_ap_tpu;

static bool sony_a7m4_get_sdio_host(Object *obj, Error **errp)
{
    return a7m4_sdio_host;
}

static void sony_a7m4_set_sdio_host(Object *obj, bool value, Error **errp)
{
    a7m4_sdio_host = value;
}

static bool sony_a7m4_get_dw_i2c(Object *obj, Error **errp)
{
    return a7m4_dw_i2c;
}

static void sony_a7m4_set_dw_i2c(Object *obj, bool value, Error **errp)
{
    a7m4_dw_i2c = value;
}

static bool sony_a7m4_get_dw_i2c_probe(Object *obj, Error **errp)
{
    return a7m4_dw_i2c_probe;
}

static void sony_a7m4_set_dw_i2c_probe(Object *obj, bool value, Error **errp)
{
    a7m4_dw_i2c_probe = value;
}

/*
 * a7m4 M4 AP pbl_tpu (with dw-i2c=on): av-cam polls ch 4 (0xF100F014) for the
 * rear dial (0x13); "jog <ch> <delta>" adds to the 16-bit counter at +0x14.
 */
static char *sony_a7m4_get_jog(Object *obj, Error **errp)
{
    return g_strdup("");
}

static void sony_a7m4_set_jog(Object *obj, const char *value, Error **errp)
{
    unsigned ch;
    int delta;
    uint32_t *w;

    if (!a7m4_ap_tpu) {
        error_setg(errp, "jog needs dw-i2c=on (a7m4 board) and a realized machine");
        return;
    }
    if (sscanf(value, "%u %d", &ch, &delta) != 2 || ch >= 6) {
        error_setg(errp, "jog: expected '<ch 0..5> <delta>'");
        return;
    }
    w = &a7m4_ap_tpu->r[(ch * 0x1000 + 0x14) / 4];
    *w = (*w & ~0xFFFFu) | ((*w + (uint32_t)delta) & 0xFFFFu);
    error_printf("a7m4-tpu: jog ch %u %+d -> counter 0x%04x\n", ch, delta, *w & 0xFFFF);
}

/*
 * a7m4 M4: ILCE-7M4 Backup.bin map A joystick keys (ADC 0.4/0.5/0.6) and
 * runtime HMP `key` property (`qom-set /machine key "<key> press|release"`).
 */
static const struct {
    const char *name;
    bool adc;
    unsigned a, b, level;
} a7m4_ap_key_names[] = {
    { "js-left",  true,  0, 4, (0x000 + 0x05B) / 2 },
    { "js-right", true,  0, 4, (0x1D6 + 0x228) / 2 },
    { "js-down",  true,  0, 5, (0x000 + 0x05B) / 2 },
    { "js-up",    true,  0, 5, (0x1D6 + 0x228) / 2 },
    { "js-push",  true,  0, 6, (0x000 + 0x05B) / 2 },
};

static void a7m4_ap_key_apply(SonyA6700MachineState *ms, A6700ApKeyEv *e,
                              unsigned no, uint64_t now)
{
    if (e->front_bit >= 0) {
        A6700CpStub *cp = ms->front_cp;

        cp->front_word = (cp->front_word & ~(1U << e->front_bit)) |
                         ((uint32_t)e->level << e->front_bit);
        error_printf("a7m4-keys: #%u guest %.3f s %s -> cp-front-key LOOKAHEAD "
                     "word 0x6000 bit %d = %d (word 0x%03x)\n", no, now / 1e9,
                     e->text, e->front_bit, e->level, cp->front_word);
    } else if (e->adc) {
        a6700_adc_set_key_level(ms->adc_dev, e->unit_or_port, e->port_or_pin,
                                e->level);
        error_printf("a7m4-keys: #%u guest %.3f s %s -> ADC unit %u port %u "
                     "level %s0x%03x\n", no, now / 1e9, e->text,
                     e->unit_or_port, e->port_or_pin,
                     e->level < 0 ? "released " : "",
                     e->level < 0 ? ms->adc_released : (unsigned)e->level);
    } else {
        qemu_set_irq(qdev_get_gpio_in(ms->gpio_dev,
                                      e->unit_or_port * A6700_GPIO_NPIN +
                                      e->port_or_pin), e->level);
        error_printf("a7m4-keys: #%u guest %.3f s %s -> GPIO %u.%u level %d\n",
                     no, now / 1e9, e->text, e->unit_or_port, e->port_or_pin,
                     e->level);
    }
}

static const char *a7m4_ap_key_parse(SonyA6700MachineState *ms, const char *key,
                                     bool press, A6700ApKeyEv *e)
{
    unsigned a, b, lv = 0, j;
    bool ok = false;

    e->front_bit = -1;
    for (j = 0; j < ARRAY_SIZE(a6700_ap_front_names); j++) {
        if (!strcmp(key, a6700_ap_front_names[j].name)) {
            if (!ms->front_cp) {
                return "front key needs cp-front-key=on";
            }
            e->front_bit = a6700_ap_front_names[j].bit;
            e->level = press ? (int32_t)a6700_ap_front_names[j].pressed :
                       (int32_t)!a6700_ap_front_names[j].pressed;
            return NULL;
        }
    }
    for (j = 0; j < ARRAY_SIZE(a6700_ap_key_names); j++) {
        if (!strcmp(key, a6700_ap_key_names[j].name)) {
            e->adc = a6700_ap_key_names[j].adc;
            e->unit_or_port = a6700_ap_key_names[j].a;
            e->port_or_pin = a6700_ap_key_names[j].b;
            lv = a6700_ap_key_names[j].level;
            ok = true;
        }
    }
    for (j = 0; !ok && j < ARRAY_SIZE(a7m4_ap_key_names); j++) {
        if (!strcmp(key, a7m4_ap_key_names[j].name)) {
            e->adc = a7m4_ap_key_names[j].adc;
            e->unit_or_port = a7m4_ap_key_names[j].a;
            e->port_or_pin = a7m4_ap_key_names[j].b;
            lv = a7m4_ap_key_names[j].level;
            ok = true;
        }
    }
    if (!ok && sscanf(key, "adc%u.%u=%i", &a, &b, (int *)&lv) == 3) {
        e->adc = true;
        e->unit_or_port = a;
        e->port_or_pin = b;
        ok = a < A6700_ADC_NCH && b < A6700_ADC_NPORT && lv <= 0xFFFF;
    } else if (!ok && sscanf(key, "gpio%u.%u=%u", &a, &b, &lv) == 3) {
        e->adc = false;
        e->unit_or_port = a;
        e->port_or_pin = b;
        ok = a < A6700_GPIO_NPORT && b < A6700_GPIO_NPIN && lv <= 1;
    }
    if (!ok) {
        return "unknown key";
    }
    if (e->adc) {
        e->level = press ? (int32_t)lv : -1;
        if (!ms->adc_dev) {
            return "ADC key needs adc-complete=on";
        }
    } else {
        e->level = press ? (int32_t)lv : (int32_t)!lv;
        if (!ms->gpio_dev) {
            return "GPIO key needs gpio-model=on";
        }
    }
    return NULL;
}

static char *sony_a7m4_get_key(Object *obj, Error **errp)
{
    return g_strdup("");
}

static void sony_a7m4_set_key(Object *obj, const char *value, Error **errp)
{
    SonyA6700MachineState *ms = (SonyA6700MachineState *)obj;
    static unsigned no;
    A6700ApKeyEv e = { 0 };
    char key[40], act[16];
    const char *why;

    if (!phase_check(PHASE_MACHINE_READY)) {
        error_setg(errp, "key: machine not running yet");
        return;
    }
    if (sscanf(value, "%39s %15s", key, act) != 2 ||
        (strcmp(act, "press") && strcmp(act, "release"))) {
        error_setg(errp, "key: expected '<key> press|release'");
        return;
    }
    why = a7m4_ap_key_parse(ms, key, !strcmp(act, "press"), &e);
    if (why) {
        error_setg(errp, "key '%s': %s", key, why);
        return;
    }
    g_strlcpy(e.text, value, sizeof(e.text));
    e.t_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    a7m4_ap_key_apply(ms, &e, ++no, e.t_ns);
}

static void a7m4_ap_init_peripherals(SonyA6700MachineState *ms,
                                     MemoryRegion *sysmem,
                                     DeviceState *gic,
                                     MemoryRegion *dma)
{
    if (a7m4_sdio_host) {
        /*
         * a7m4: Wi-Fi SDIO port ([MMC2][SDIO], udif mmc2 = 0xF10D8000, SPI 178).
         * Provides SDHCI clock-control stability so libWlanResource does not trap;
         * bus is empty (no BCM4339 model yet).
         */
        DeviceState *sd3 = qdev_new("generic-sdhci");

        object_property_set_link(OBJECT(sd3), "dma", OBJECT(dma), &error_fatal);
        qdev_prop_set_uint8(sd3, "sd-spec-version", 3);
        qdev_prop_set_uint64(sd3, "capareg", 0x156CC8B0);
        qdev_prop_set_bit(sd3, "adma64-16byte", true);
        qdev_prop_set_bit(sd3, "v4-blkcnt32", true);
        sysbus_realize_and_unref(SYS_BUS_DEVICE(sd3), &error_fatal);
        sysbus_mmio_map_overlap(SYS_BUS_DEVICE(sd3), 0, 0xF10D8000, 1);
        sysbus_connect_irq(SYS_BUS_DEVICE(sd3), 0, qdev_get_gpio_in(gic, 178));
        error_printf("a7m4-sdio: SDIO SDHCI 0xF10D8000 SPI 178, no card\n");
    }

    if (a7m4_dw_i2c) {
        /*
         * a7m4 M4: DT i2c0/i2c1 (snps,designware-i2c, 0xF1012000/0xF1013000,
         * SPI 216/217) + AP pbl_tpu (0xF100B000, ch 4 = rear dial).
         */
        static const hwaddr base[2] = { 0xF1012000ULL, 0xF1013000ULL };
        unsigned n;

        for (n = 0; n < 2; n++) {
            DeviceState *i2c = qdev_new("designware-i2c");

            sysbus_realize_and_unref(SYS_BUS_DEVICE(i2c), &error_fatal);
            sysbus_mmio_map_overlap(SYS_BUS_DEVICE(i2c), 0, base[n], 1);
            sysbus_connect_irq(SYS_BUS_DEVICE(i2c), 0, qdev_get_gpio_in(gic, 0xD8 + n));
            a7m4_dw_i2c_dev[n] = i2c;
            if (a7m4_dw_i2c_probe) {
                I2CBus *bus = I2C_BUS(qdev_get_child_bus(i2c, "i2c-bus"));
                unsigned a;

                for (a = 0x08; a < 0x78; a++) {
                    I2CSlave *sl = i2c_slave_new(TYPE_A7M4_I2C_PROBE, a);

                    A7M4_I2C_PROBE(sl)->bus = n;
                    i2c_slave_realize_and_unref(sl, bus, &error_fatal);
                }
            }
        }
        error_printf("a7m4-i2c: designware-i2c i2c0 0xF1012000 SPI 216, "
                     "i2c1 0xF1013000 SPI 217\n");
        a7m4_ap_tpu = a6700_create_regs(sysmem, "a7m4-tpu", 0xF100B000ULL,
                                        6 * 0x1000, false);
    }
}

/* ---- sony-a7m4 machine subtype registration ---- */
static void sony_a7m4_machine_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    mc->desc = "Sony ILCE-7M4 / A7 IV (CXD90057) AP machine (sony-a6700 subtype)";
    mc->default_ram_id = "a7m4.ram";
    /* kemco limits the kernel to mem=4G; the DTB declares 8 GiB at 0x4_0000_0000. */
    mc->default_ram_size = 4 * GiB;

    object_class_property_add_str(oc, "key", sony_a7m4_get_key, sony_a7m4_set_key);
    object_class_property_set_description(oc, "key",
                                          "[input] runtime '<key> press|release' (ap-keys "
                                          "grammar + A7 IV joystick), via qom-set /machine key ...");
    object_class_property_add_bool(oc, "cp-link-generic",
                                   a7m4_link_generic_get, a7m4_link_generic_set);
    object_class_property_set_description(oc, "cp-link-generic",
                                          "[a7m4] address-translating pciedma list copier over "
                                          "cp-link for the ILCE-7M4 ring geometry (default off)");
    object_class_property_add_bool(oc, "dw-i2c", sony_a7m4_get_dw_i2c,
                                   sony_a7m4_set_dw_i2c);
    object_class_property_set_description(oc, "dw-i2c",
                                          "[model] a7m4: DesignWare I2C controllers i2c0/i2c1 at "
                                          "0xF1012000/0xF1013000, SPI 216/217 (default: off)");
    object_class_property_add_bool(oc, "dw-i2c-probe", sony_a7m4_get_dw_i2c_probe,
                                   sony_a7m4_set_dw_i2c_probe);
    object_class_property_set_description(oc, "dw-i2c-probe",
                                          "[diagnostic] a7m4: log-and-NACK slaves on every address "
                                          "of i2c0/i2c1 (needs dw-i2c=on; default: off)");
    object_class_property_add_str(oc, "jog", sony_a7m4_get_jog, sony_a7m4_set_jog);
    object_class_property_set_description(oc, "jog",
                                          "runtime (qom-set): '<ch> <delta>' adds to the AP pbl_tpu "
                                          "counter 0xF100B014 + ch * 0x1000 (ch 4 = rear dial [I])");
    object_class_property_add_bool(oc, "sdio-host", sony_a7m4_get_sdio_host,
                                   sony_a7m4_set_sdio_host);
    object_class_property_set_description(oc, "sdio-host",
                                          "[stand-in] a7m4: SDIO (WiFi) SDHCI at 0xF10D8000, SPI 178 "
                                          "with an empty bus (default: off)");
}

static const TypeInfo sony_a7m4_machine_type = {
    .name       = MACHINE_TYPE_NAME("sony-a7m4"),
    .parent     = MACHINE_TYPE_NAME("sony-a6700"),
    .class_init = sony_a7m4_machine_class_init,
};

static void sony_a7m4_machine_register(void)
{
    type_register_static(&a7m4_i2c_probe_info);
    type_register_static(&sony_a7m4_machine_type);
}

type_init(sony_a7m4_machine_register)
