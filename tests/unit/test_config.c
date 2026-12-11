/* test_config.c - config/gvx-port.toml as gvxctl reads it (gvxctl/config.c) */
#include "harness.h"
#include "gvxctl.h"
#include <unistd.h>

static char path[512];

static int load_text(const char *text, struct gvx_cfg *c, char *err, size_t n)
{
    FILE *f = fopen(path, "w");
    fputs(text, f);
    fclose(f);
    return gvx_cfg_load(c, path, err, n);
}

TEST(defaults)
{
    struct gvx_cfg c;
    char err[256];
    CHECK_EQ(gvx_cfg_load(&c, "/nonexistent/gvx-port.toml", err, sizeof err), 0);
    CHECK_EQ(c.sds, 0);
    CHECK_EQ(c.standalone, 0);
    CHECK_EQ(c.router, 1);
    CHECK_EQ(c.nethub_port, 3333);
    CHECK_EQ(c.nethub_max_frame, 1024);
    CHECK_STREQ(c.domain, "Home");
    CHECK_STREQ(c.organization, "Xerox");
    CHECK_STREQ(c.backend, "pcap");
    /* the default text is the defaults */
    struct gvx_cfg d;
    CHECK_EQ(load_text(gvx_cfg_default_text, &d, err, sizeof err), 0);
    CHECK(!memcmp(&c, &d, sizeof c));
}

TEST(values)
{
    struct gvx_cfg c;
    char err[256];
    CHECK_EQ(load_text("[session]\nsds = true   # comment\nvps = 2\n[xns]\ndomain = \"Dom # 1\"\nrouter = false\n"
                       "[network]\nbackend = \"nethub\"\n[nethub]\nmax_frame = 1514\n", &c, err, sizeof err), 0);
    CHECK_EQ(c.sds, 1);
    CHECK_EQ(c.vps, 2);
    CHECK_STREQ(c.domain, "Dom # 1");
    CHECK_EQ(c.router, 0);
    CHECK_STREQ(c.backend, "nethub");
    CHECK_EQ(c.nethub_max_frame, 1514);
}

TEST(errors)
{
    struct gvx_cfg c;
    char err[256];
    CHECK_EQ(load_text("[session]\nsdss = true\n", &c, err, sizeof err), -1);
    CHECK(strstr(err, ":2: unknown key session.sdss") != NULL);
    CHECK_EQ(load_text("[sesion]\n", &c, err, sizeof err), -1);
    CHECK(strstr(err, "unknown section") != NULL);
    CHECK_EQ(load_text("[session]\nsds = yes\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[xns]\ndomain = Home\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[session]\nvps = x\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[network]\nbackend = \"token-ring\"\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[nethub]\nmax_frame = 9000\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("sds = true\n", &c, err, sizeof err), -1);
}

int main(void)
{
    const char *t = getenv("TMPDIR");
    snprintf(path, sizeof path, "%s/gvxcfg.%d.toml", t && *t ? t : "/tmp", (int)getpid());
    RUN(defaults);
    RUN(values);
    RUN(errors);
    unlink(path);
    return harness_done();
}
