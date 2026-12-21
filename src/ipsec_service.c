#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/xfrm.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/xattr.h>
#include <time.h>
#include <unistd.h>

#define SOCK_PATH "/dev/socket/ipsec_socket"
#define LOG_PATH  "/data/local/tmp/ipsec_service.log"

struct ims_ipsec_msg {
    uint32_t opcode;          /* 0x000: 1=ADD, 3=DELETE */
    uint32_t spi_uc_ps;       /* 0x004: outbound UE(Uc) -> PCSCF(Ps) */
    uint32_t spi_us_pc;       /* 0x008: outbound UE(Us) -> PCSCF(Pc) */
    uint32_t spi_pc_us;       /* 0x00c: inbound  PCSCF(Pc) -> UE(Us) */
    uint32_t spi_ps_uc;       /* 0x010: inbound  PCSCF(Ps) -> UE(Uc) */
    uint32_t protocol;        /* 0x014: 3=ESP */
    uint32_t lifetime;        /* 0x018 */
    uint32_t pad1[2];         /* 0x01c..0x023 */
    uint32_t mode;            /* 0x024: 1=transport */
    uint32_t transform;       /* 0x028: 2 */
    uint32_t encr_algo;       /* 0x02c: 3=des-ede3-cbc, 12=aes-cbc, 11=null */
    uint8_t  encr_key[192];   /* 0x030..0x0ef */
    uint32_t encr_key_len;    /* 0x0f0 */
    uint32_t integ_algo;      /* 0x0f4: 2=hmac-md5-96, 3=hmac-sha-1-96 */
    uint8_t  integ_key[192];  /* 0x0f8..0x1b7 */
    uint32_t integ_key_len;   /* 0x1b8 */
    uint32_t ip_version;      /* 0x1bc: 0=IPv4, 1=IPv6 */
    char     ue_addr[48];     /* 0x1c0..0x1ef */
    char     proxy_addr[48];  /* 0x1f0..0x21f */
    uint32_t uc_port;         /* 0x220 */
    uint32_t us_port;         /* 0x224 */
    uint32_t pc_port;         /* 0x228 */
    uint32_t ps_port;         /* 0x22c */
    uint32_t pad2;            /* 0x230 */
    uint32_t app_proto;       /* 0x234 */
};

_Static_assert(sizeof(struct ims_ipsec_msg) == 0x238, "msg size must be 0x238");
_Static_assert(offsetof(struct ims_ipsec_msg, spi_ps_uc) == 0x010, "spi_ps_uc offset");
_Static_assert(offsetof(struct ims_ipsec_msg, encr_algo) == 0x02c, "encr_algo offset");
_Static_assert(offsetof(struct ims_ipsec_msg, encr_key) == 0x030, "encr_key offset");
_Static_assert(offsetof(struct ims_ipsec_msg, encr_key_len) == 0x0f0, "encr_key_len offset");
_Static_assert(offsetof(struct ims_ipsec_msg, integ_algo) == 0x0f4, "integ_algo offset");
_Static_assert(offsetof(struct ims_ipsec_msg, integ_key) == 0x0f8, "integ_key offset");
_Static_assert(offsetof(struct ims_ipsec_msg, integ_key_len) == 0x1b8, "integ_key_len offset");
_Static_assert(offsetof(struct ims_ipsec_msg, ip_version) == 0x1bc, "ip_version offset");
_Static_assert(offsetof(struct ims_ipsec_msg, ue_addr) == 0x1c0, "ue_addr offset");
_Static_assert(offsetof(struct ims_ipsec_msg, proxy_addr) == 0x1f0, "proxy_addr offset");
_Static_assert(offsetof(struct ims_ipsec_msg, uc_port) == 0x220, "uc_port offset");
_Static_assert(offsetof(struct ims_ipsec_msg, ps_port) == 0x22c, "ps_port offset");
_Static_assert(offsetof(struct ims_ipsec_msg, app_proto) == 0x234, "app_proto offset");

static FILE *g_log = NULL;
static int g_nl = -1;
static uint32_t g_seq = 1;

static void log_msg(const char *fmt, ...) {
    if (!g_log) return;
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    fprintf(g_log, "[%ld.%03ld] ", (long)ts.tv_sec, ts.tv_nsec / 1000000);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fprintf(g_log, "\n");
    fflush(g_log);
}

static int nl_init(void) {
    if (g_nl >= 0) return 0;
    g_nl = socket(AF_NETLINK, SOCK_RAW, NETLINK_XFRM);
    if (g_nl < 0) {
        log_msg("NETLINK_XFRM socket() failed: %d (%s)", errno, strerror(errno));
        return -1;
    }
    struct sockaddr_nl sa;
    memset(&sa, 0, sizeof(sa));
    sa.nl_family = AF_NETLINK;
    if (bind(g_nl, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        log_msg("NETLINK_XFRM bind() failed: %d (%s)", errno, strerror(errno));
        close(g_nl);
        g_nl = -1;
        return -1;
    }
    return 0;
}

static int nl_talk(struct nlmsghdr *nlh) {
    if (nl_init() < 0) return -1;
    nlh->nlmsg_seq = g_seq++;
    nlh->nlmsg_pid = 0;

    struct sockaddr_nl dst;
    memset(&dst, 0, sizeof(dst));
    dst.nl_family = AF_NETLINK;

    ssize_t s = sendto(g_nl, nlh, nlh->nlmsg_len, 0, (struct sockaddr *)&dst, sizeof(dst));
    if (s < 0) {
        log_msg("nl sendto failed: %d (%s)", errno, strerror(errno));
        return -errno;
    }

    uint8_t resp[4096];
    ssize_t r = recv(g_nl, resp, sizeof(resp), 0);
    if (r < (ssize_t)sizeof(struct nlmsghdr)) {
        log_msg("nl recv failed: r=%zd errno=%d", r, errno);
        return -1;
    }
    struct nlmsghdr *rh = (struct nlmsghdr *)resp;
    if (rh->nlmsg_type == NLMSG_ERROR) {
        struct nlmsgerr *err = (struct nlmsgerr *)NLMSG_DATA(rh);
        return err->error; /* 0 on ACK success, negative errno on error */
    }
    return 0;
}

static void add_rta(struct nlmsghdr *nlh, size_t maxlen, uint16_t type,
                    const void *data, size_t alen) {
    size_t rta_len = RTA_LENGTH(alen);
    size_t cur_len = NLMSG_ALIGN(nlh->nlmsg_len);
    if (cur_len + RTA_ALIGN(rta_len) > maxlen) return;
    struct rtattr *rta = (struct rtattr *)((uint8_t *)nlh + cur_len);
    rta->rta_type = type;
    rta->rta_len = (uint16_t)rta_len;
    if (alen > 0) memcpy(RTA_DATA(rta), data, alen);
    nlh->nlmsg_len = (uint32_t)(cur_len + RTA_ALIGN(rta_len));
}

static int xfrm_add_sa(const xfrm_address_t *src, const xfrm_address_t *dst,
                       uint16_t family, uint32_t spi,
                       const char *auth_name, const uint8_t *ik, size_t ik_len,
                       const char *enc_name, const uint8_t *ck, size_t ck_len) {
    struct {
        struct nlmsghdr nlh;
        struct xfrm_usersa_info sa;
        uint8_t attrs[512];
    } req;
    memset(&req, 0, sizeof(req));

    req.nlh.nlmsg_len = NLMSG_LENGTH(sizeof(req.sa));
    req.nlh.nlmsg_type = XFRM_MSG_NEWSA;
    req.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;

    req.sa.sel.family = family;
    req.sa.id.daddr = *dst;
    req.sa.id.spi = htonl(spi);
    req.sa.id.proto = IPPROTO_ESP;
    req.sa.saddr = *src;
    req.sa.lft.soft_byte_limit = XFRM_INF;
    req.sa.lft.hard_byte_limit = XFRM_INF;
    req.sa.lft.soft_packet_limit = XFRM_INF;
    req.sa.lft.hard_packet_limit = XFRM_INF;
    req.sa.family = family;
    req.sa.mode = XFRM_MODE_TRANSPORT;

    /* Auth algo (truncated 96-bit per 3GPP TS 33.203) */
    uint8_t auth_buf[sizeof(struct xfrm_algo_auth) + 64];
    memset(auth_buf, 0, sizeof(auth_buf));
    struct xfrm_algo_auth *aa = (struct xfrm_algo_auth *)auth_buf;
    strncpy(aa->alg_name, auth_name, sizeof(aa->alg_name) - 1);
    aa->alg_key_len = (uint32_t)(ik_len * 8);
    aa->alg_trunc_len = 96;
    memcpy(aa->alg_key, ik, ik_len);
    add_rta(&req.nlh, sizeof(req), XFRMA_ALG_AUTH_TRUNC, auth_buf,
            sizeof(struct xfrm_algo_auth) + ik_len);

    /* Encryption algo */
    uint8_t enc_buf[sizeof(struct xfrm_algo) + 64];
    memset(enc_buf, 0, sizeof(enc_buf));
    struct xfrm_algo *ea = (struct xfrm_algo *)enc_buf;
    strncpy(ea->alg_name, enc_name, sizeof(ea->alg_name) - 1);
    ea->alg_key_len = (uint32_t)(ck_len * 8);
    if (ck_len > 0) memcpy(ea->alg_key, ck, ck_len);
    add_rta(&req.nlh, sizeof(req), XFRMA_ALG_CRYPT, enc_buf,
            sizeof(struct xfrm_algo) + ck_len);

    int rc = nl_talk(&req.nlh);
    if (rc == -EEXIST) {
        req.nlh.nlmsg_type = XFRM_MSG_UPDSA;
        rc = nl_talk(&req.nlh);
    }
    if (rc != 0) {
        log_msg("XFRM_MSG_NEWSA/UPDSA failed rc=%d (%s) spi=0x%08x", rc, strerror(-rc), spi);
    }
    return rc;
}

static int xfrm_del_sa(const xfrm_address_t *dst, uint16_t family, uint32_t spi) {
    struct {
        struct nlmsghdr nlh;
        struct xfrm_usersa_id id;
    } req;
    memset(&req, 0, sizeof(req));
    req.nlh.nlmsg_len = NLMSG_LENGTH(sizeof(req.id));
    req.nlh.nlmsg_type = XFRM_MSG_DELSA;
    req.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;
    req.id.daddr = *dst;
    req.id.spi = htonl(spi);
    req.id.family = family;
    req.id.proto = IPPROTO_ESP;
    return nl_talk(&req.nlh);
}

static int xfrm_op_policy(int is_add, const xfrm_address_t *src, const xfrm_address_t *dst,
                          uint16_t family, uint8_t l4_proto,
                          uint16_t sport, uint16_t dport,
                          uint8_t dir, uint32_t spi) {
    uint8_t plen = (family == AF_INET6) ? 128 : 32;
    if (is_add) {
        struct {
            struct nlmsghdr nlh;
            struct xfrm_userpolicy_info pol;
            uint8_t attrs[256];
        } req;
        memset(&req, 0, sizeof(req));
        req.nlh.nlmsg_len = NLMSG_LENGTH(sizeof(req.pol));
        req.nlh.nlmsg_type = XFRM_MSG_UPDPOLICY;
        req.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;

        req.pol.sel.daddr = *dst;
        req.pol.sel.saddr = *src;
        req.pol.sel.dport = htons(dport);
        req.pol.sel.dport_mask = 0xffff;
        req.pol.sel.sport = htons(sport);
        req.pol.sel.sport_mask = 0xffff;
        req.pol.sel.family = family;
        req.pol.sel.prefixlen_d = plen;
        req.pol.sel.prefixlen_s = plen;
        req.pol.sel.proto = l4_proto;

        req.pol.lft.soft_byte_limit = XFRM_INF;
        req.pol.lft.hard_byte_limit = XFRM_INF;
        req.pol.lft.soft_packet_limit = XFRM_INF;
        req.pol.lft.hard_packet_limit = XFRM_INF;
        req.pol.dir = dir;
        req.pol.action = XFRM_POLICY_ALLOW;

        struct xfrm_user_tmpl tmpl;
        memset(&tmpl, 0, sizeof(tmpl));
        tmpl.id.daddr = *dst;
        tmpl.id.spi = htonl(spi);
        tmpl.id.proto = IPPROTO_ESP;
        tmpl.family = family;
        tmpl.saddr = *src;
        tmpl.mode = XFRM_MODE_TRANSPORT;
        tmpl.aalgos = ~0U;
        tmpl.ealgos = ~0U;
        tmpl.calgos = ~0U;
        add_rta(&req.nlh, sizeof(req), XFRMA_TMPL, &tmpl, sizeof(tmpl));

        int rc = nl_talk(&req.nlh);
        if (rc != 0) {
            log_msg("XFRM_MSG_UPDPOLICY failed rc=%d (%s) dir=%u proto=%u %u->%u spi=0x%08x",
                    rc, strerror(-rc), dir, l4_proto, sport, dport, spi);
        }
        return rc;
    } else {
        struct {
            struct nlmsghdr nlh;
            struct xfrm_userpolicy_id pid;
        } req;
        memset(&req, 0, sizeof(req));
        req.nlh.nlmsg_len = NLMSG_LENGTH(sizeof(req.pid));
        req.nlh.nlmsg_type = XFRM_MSG_DELPOLICY;
        req.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;

        req.pid.sel.daddr = *dst;
        req.pid.sel.saddr = *src;
        req.pid.sel.dport = htons(dport);
        req.pid.sel.dport_mask = 0xffff;
        req.pid.sel.sport = htons(sport);
        req.pid.sel.sport_mask = 0xffff;
        req.pid.sel.family = family;
        req.pid.sel.prefixlen_d = plen;
        req.pid.sel.prefixlen_s = plen;
        req.pid.sel.proto = l4_proto;
        req.pid.dir = dir;
        return nl_talk(&req.nlh);
    }
}

static void handle_msg(const struct ims_ipsec_msg *m) {
    char ue[49], proxy[49];
    memcpy(ue, m->ue_addr, 48);
    ue[48] = '\0';
    memcpy(proxy, m->proxy_addr, 48);
    proxy[48] = '\0';

    uint16_t family = (m->ip_version == 1) ? AF_INET6 : AF_INET;
    log_msg("MSG op=%u ipver=%u ue=%s proxy=%s Uc=%u Us=%u Pc=%u Ps=%u "
            "UcPs=%u UsPc=%u PcUs=%u PsUc=%u encr=%u(len=%u) integ=%u(len=%u)",
            m->opcode, m->ip_version, ue, proxy,
            m->uc_port, m->us_port, m->pc_port, m->ps_port,
            m->spi_uc_ps, m->spi_us_pc, m->spi_pc_us, m->spi_ps_uc,
            m->encr_algo, m->encr_key_len, m->integ_algo, m->integ_key_len);

    xfrm_address_t ue_ip, px_ip;
    memset(&ue_ip, 0, sizeof(ue_ip));
    memset(&px_ip, 0, sizeof(px_ip));
    if (inet_pton(family, ue, &ue_ip) != 1 || inet_pton(family, proxy, &px_ip) != 1) {
        log_msg("ERROR inet_pton failed: ue='%s' proxy='%s'", ue, proxy);
        return;
    }

    if (m->opcode == 1) {
        /* Integrity algo + key (3GPP TS 33.203 Annex H) */
        const char *auth_name = "hmac(md5)";
        uint8_t ik[64];
        size_t ik_len = m->integ_key_len;
        if (ik_len > 64) ik_len = 64;
        memset(ik, 0, sizeof(ik));
        memcpy(ik, m->integ_key, ik_len);
        if (m->integ_algo == 3) {
            auth_name = "hmac(sha1)";
            if (ik_len == 16) ik_len = 20;
        }

        /* Encryption algo + key (3GPP TS 33.203 Annex H) */
        const char *enc_name = "ecb(cipher_null)";
        uint8_t ck[64];
        size_t ck_len = m->encr_key_len;
        if (ck_len > 64) ck_len = 64;
        memset(ck, 0, sizeof(ck));
        memcpy(ck, m->encr_key, ck_len);
        if (m->encr_algo == 3) {
            enc_name = "cbc(des3_ede)";
            if (ck_len == 16) {
                memcpy(ck + 16, ck, 8);
                ck_len = 24;
            }
        } else if (m->encr_algo == 12) {
            enc_name = "cbc(aes)";
        } else {
            enc_name = "ecb(cipher_null)";
            ck_len = 0;
        }

        int e = 0;
        e |= xfrm_add_sa(&ue_ip, &px_ip, family, m->spi_uc_ps, auth_name, ik, ik_len, enc_name, ck, ck_len);
        e |= xfrm_add_sa(&px_ip, &ue_ip, family, m->spi_ps_uc, auth_name, ik, ik_len, enc_name, ck, ck_len);
        e |= xfrm_add_sa(&ue_ip, &px_ip, family, m->spi_us_pc, auth_name, ik, ik_len, enc_name, ck, ck_len);
        e |= xfrm_add_sa(&px_ip, &ue_ip, family, m->spi_pc_us, auth_name, ik, ik_len, enc_name, ck, ck_len);

        const uint8_t protos[2] = { IPPROTO_TCP, IPPROTO_UDP };
        for (int i = 0; i < 2; i++) {
            e |= xfrm_op_policy(1, &ue_ip, &px_ip, family, protos[i], (uint16_t)m->uc_port, (uint16_t)m->ps_port, XFRM_POLICY_OUT, m->spi_uc_ps);
            e |= xfrm_op_policy(1, &px_ip, &ue_ip, family, protos[i], (uint16_t)m->ps_port, (uint16_t)m->uc_port, XFRM_POLICY_IN,  m->spi_ps_uc);
            e |= xfrm_op_policy(1, &ue_ip, &px_ip, family, protos[i], (uint16_t)m->us_port, (uint16_t)m->pc_port, XFRM_POLICY_OUT, m->spi_us_pc);
            e |= xfrm_op_policy(1, &px_ip, &ue_ip, family, protos[i], (uint16_t)m->pc_port, (uint16_t)m->us_port, XFRM_POLICY_IN,  m->spi_pc_us);
        }
        log_msg("ADD complete (rc=%d, 4 SAs + 8 policies via NETLINK_XFRM)", e);
    } else if (m->opcode == 3) {
        const uint8_t protos[2] = { IPPROTO_TCP, IPPROTO_UDP };
        for (int i = 0; i < 2; i++) {
            xfrm_op_policy(0, &ue_ip, &px_ip, family, protos[i], (uint16_t)m->uc_port, (uint16_t)m->ps_port, XFRM_POLICY_OUT, 0);
            xfrm_op_policy(0, &px_ip, &ue_ip, family, protos[i], (uint16_t)m->ps_port, (uint16_t)m->uc_port, XFRM_POLICY_IN,  0);
            xfrm_op_policy(0, &ue_ip, &px_ip, family, protos[i], (uint16_t)m->us_port, (uint16_t)m->pc_port, XFRM_POLICY_OUT, 0);
            xfrm_op_policy(0, &px_ip, &ue_ip, family, protos[i], (uint16_t)m->pc_port, (uint16_t)m->us_port, XFRM_POLICY_IN,  0);
        }
        xfrm_del_sa(&px_ip, family, m->spi_uc_ps);
        xfrm_del_sa(&px_ip, family, m->spi_us_pc);
        xfrm_del_sa(&ue_ip, family, m->spi_pc_us);
        xfrm_del_sa(&ue_ip, family, m->spi_ps_uc);
        log_msg("DELETE complete");
    } else {
        log_msg("UNKNOWN opcode=%u", m->opcode);
    }
}

static ssize_t read_full(int fd, void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < len) {
        ssize_t r = read(fd, p + got, len - got);
        if (r == 0) return (ssize_t)got;
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        got += (size_t)r;
    }
    return (ssize_t)got;
}

int main(int argc, char **argv) {
    if (argc < 2 || strcmp(argv[1], "-f") != 0) {
        pid_t p = fork();
        if (p < 0) return 1;
        if (p > 0) _exit(0);
        setsid();
        p = fork();
        if (p < 0) _exit(1);
        if (p > 0) _exit(0);
        chdir("/");
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            dup2(dn, 0);
            dup2(dn, 1);
            dup2(dn, 2);
            if (dn > 2) close(dn);
        }
    }
    signal(SIGPIPE, SIG_IGN);
    g_log = fopen(LOG_PATH, "a");
    log_msg("IPSecService (NETLINK_XFRM) starting (pid=%d)", (int)getpid());
    nl_init();

    unlink(SOCK_PATH);
    int srv = socket(AF_UNIX, SOCK_STREAM, 0);
    if (srv < 0) {
        log_msg("socket() failed: %s", strerror(errno));
        return 1;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, SOCK_PATH, sizeof(addr.sun_path) - 1);

    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        log_msg("bind(%s) failed: %s", SOCK_PATH, strerror(errno));
        return 1;
    }
    chown(SOCK_PATH, 0, 1000);
    chmod(SOCK_PATH, 0666);
    const char *ctx = "u:object_r:ipsec_socket:s0";
    if (lsetxattr(SOCK_PATH, "security.selinux", ctx, strlen(ctx) + 1, 0) < 0) {
        log_msg("lsetxattr warning: %s", strerror(errno));
    }

    if (listen(srv, 8) < 0) {
        log_msg("listen() failed: %s", strerror(errno));
        return 1;
    }
    log_msg("Listening on %s", SOCK_PATH);

    struct pollfd pfds[16];
    int nfds = 1;
    pfds[0].fd = srv;
    pfds[0].events = POLLIN;

    for (;;) {
        int pr = poll(pfds, (nfds_t)nfds, -1);
        if (pr < 0) {
            if (errno == EINTR) continue;
            log_msg("poll error: %s", strerror(errno));
            break;
        }
        if (pfds[0].revents & POLLIN) {
            int cli = accept(srv, NULL, NULL);
            if (cli >= 0) {
                log_msg("Client connected fd=%d", cli);
                if (nfds < 16) {
                    pfds[nfds].fd = cli;
                    pfds[nfds].events = POLLIN;
                    nfds++;
                } else {
                    close(cli);
                }
            }
        }
        for (int i = 1; i < nfds; i++) {
            if (pfds[i].revents & (POLLIN | POLLHUP | POLLERR)) {
                struct ims_ipsec_msg msg;
                ssize_t r = read_full(pfds[i].fd, &msg, sizeof(msg));
                if (r == (ssize_t)sizeof(msg)) {
                    handle_msg(&msg);
                } else {
                    log_msg("Client fd=%d disconnected (r=%zd)", pfds[i].fd, r);
                    close(pfds[i].fd);
                    pfds[i] = pfds[nfds - 1];
                    nfds--;
                    i--;
                }
            }
        }
    }
    return 0;
}
