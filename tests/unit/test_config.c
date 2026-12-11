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
    CHECK_STREQ(c.backend, "nethub");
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
    /* the local backend is gone */
    CHECK_EQ(load_text("[network]\nbackend = \"local\"\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[nethub]\nmax_frame = 9000\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("sds = true\n", &c, err, sizeof err), -1);
}

TEST(new_keys)
{
    struct gvx_cfg c;
    char err[256];
    CHECK_EQ(load_text("[session]\nswitches = \"N\"\nkeyboard = \"LinuxPC101Keyboard.data\"\ntimezone = \"Europe/Berlin\"\n"
                       "[display]\ngeometry = \"1024x768\"\n[xns]\nhost_id = \"0a1b2c\"\n"
                       "[printing]\naction = \"save\"\npaper = \"a4\"\n"
                       "[vfs]\nhost_paths = [\"/srv/a\", \"/srv/b # not a comment\"]   # a comment\ncasefold = \"off\"\n"
                       "[nethub]\nserver = \"off\"\nlisten = \"0.0.0.0\"\n", &c, err, sizeof err), 0);
    CHECK_STREQ(c.switches, "N");
    CHECK_STREQ(c.keyboard, "LinuxPC101Keyboard.data");
    CHECK_STREQ(c.timezone, "Europe/Berlin");
    CHECK_STREQ(c.geometry, "1024x768");
    CHECK_STREQ(c.host_id, "0a1b2c");
    CHECK_STREQ(c.print_action, "save");
    CHECK_STREQ(c.paper, "a4");
    CHECK_EQ(c.nhost_paths, 2);
    CHECK_STREQ(c.host_paths[0], "/srv/a");
    CHECK_STREQ(c.host_paths[1], "/srv/b # not a comment");
    CHECK_STREQ(c.casefold, "off");
    CHECK_STREQ(c.nethub_server, "off");
    CHECK_STREQ(c.nethub_listen, "0.0.0.0");
    CHECK_EQ(load_text("[vfs]\nhost_paths = []\n", &c, err, sizeof err), 0);
    CHECK_EQ(c.nhost_paths, 0);
    /* what config show prints reads back the same */
    struct gvx_cfg d;
    CHECK_EQ(load_text("[xns]\ndomain = \"Quote \\\" and \\\\ back\"\n[vfs]\nhost_paths = [\"/x\"]\n", &c, err, sizeof err), 0);
    CHECK_STREQ(c.domain, "Quote \" and \\ back");
    FILE *f = fopen(path, "w");
    gvx_cfg_print(&c, f);
    fclose(f);
    CHECK_EQ(gvx_cfg_load(&d, path, err, sizeof err), 0);
    CHECK(!memcmp(&c, &d, sizeof c));
}

TEST(new_key_errors)
{
    struct gvx_cfg c;
    char err[256];
    CHECK_EQ(load_text("[xns]\nhost_id = \"xyz\"\n", &c, err, sizeof err), -1);
    CHECK(strstr(err, "host_id") != NULL);
    CHECK_EQ(load_text("[xns]\nhost_id = \"1000000\"\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[display]\ngeometry = \"big\"\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[display]\nmode = \"sun\"\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[session]\nswitches = \"N z\"\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[session]\nkeyboard = \"../x\"\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[printing]\naction = \"fax\"\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[vfs]\nhost_paths = [\"relative\"]\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[vfs]\nhost_paths = [\"/a\" \"/b\"]\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[vfs]\nhost_paths = \"/a\"\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[nethub]\nport = 70000\n", &c, err, sizeof err), -1);
    CHECK_EQ(load_text("[xns]\ndomain = \"a\" junk\n", &c, err, sizeof err), -1);
}

int main(void)
{
    const char *t = getenv("TMPDIR");
    snprintf(path, sizeof path, "%s/gvxcfg.%d.toml", t && *t ? t : "/tmp", (int)getpid());
    RUN(defaults);
    RUN(values);
    RUN(errors);
    RUN(new_keys);
    RUN(new_key_errors);
    unlink(path);
    return harness_done();
}
