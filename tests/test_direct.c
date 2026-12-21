/* Replay bounded transcripts through the same protocol code used in firmware.
 * The adapters below replace only network, card and speaker access. */
#include "../components/system/src/direct/direct.h"
#include "test.h"

static char config[CONFIG_BYTES], saved[CONFIG_BYTES], out[OS_RESPONSE_MAX + 1], wire[16384],
    last[1200];
static const char *replies[3];
static unsigned calls;
static bool posted, offline, played, committed;
static size_t limit = OS_RESPONSE_MAX;
struct channel {
    const char *bytes;
    size_t left;
    bool tls, closed;
};
static stream_t sockets[2];
static int opens;
struct transfer {
    char bytes[16];
    size_t n;
    bool upload;
};
static struct transfer transfer;

int profile_load(const char *file, char *data, size_t cap)
{
    CHECK(strstr(file, ".ini"));
    CHECK(cap > strlen(config));
    strcpy(data, config);
    return (int)strlen(data);
}
bool profile_store(const char *id, const char *contents)
{
    CHECK(direct_app(id));
    strcpy(saved, contents);
    return true;
}
bool interrupted(void)
{
    return false;
}
int network_ready(void)
{
    return offline ? OS_OFFLINE : 0;
}
uint32_t transfer_nonce(void)
{
    return 1234;
}
int ssh_request(direct_t *d)
{
    CHECK(eq(field(d, "host"), "mini.test"));
    if (!op(d, "exec"))
        return OS_DENIED;
    put(d, "shell");
    return 0;
}
int fetch_url(direct_t *d, const char *url, bool post, sink_t *sink, void *ctx)
{
    (void)d;
    CHECK(!strncmp(url, "https://", 8));
    posted = post;
    snprintf(last, sizeof last, "%s", url);
    if (calls >= 3)
        return OS_FAILED_REQUEST;
    const char *p = replies[calls++];
    if (!sink)
        return 0;
    if (!p)
        return OS_FAILED_REQUEST;
    for (; *p; p++)
        if (!sink(ctx, (const uint8_t *)p, 1))
            return OS_FAILED_REQUEST;
    return 0;
}
bool subsonic_token(const char *password, char salt[25], char token[33])
{
    CHECK(eq(password, "secret"));
    strcpy(salt, "salt");
    strcpy(token, "hash");
    return true;
}
bool decode_cover(const uint8_t *bytes, size_t n, void *pixels)
{
    CHECK(n == 3 && !memcmp(bytes, "jpg", 3));
    memset(pixels, 1, 18432);
    return true;
}
int music_command(const char *action, const os_track_t *tracks, int count, int first, direct_t *d)
{
    CHECK(d->portal);
    if (eq(action, "play")) {
        CHECK_EQ(count, 2);
        CHECK_EQ(first, 1);
        CHECK(strstr(tracks[0].source, "stream.view?u=first%20last&t=hash&s=salt"));
        CHECK(eq(tracks[1].title, "Drugi"));
        CHECK(eq(tracks[0].line, "Pola"));
        played = true;
    }
    return 0;
}
static void transcript(int index, const char *body)
{
    sockets[index] = (stream_t){.bytes = body, .left = strlen(body)};
}
stream_t *stream_open(const char *host, int port, bool tls)
{
    CHECK(eq(host, "mail.test") || eq(host, "ftp.test"));
    CHECK(tls ? (port == 993 || port == 465) : (port == 21 || port == 61234));
    if (opens > 1)
        return NULL;
    stream_t *c = &sockets[opens++];
    c->tls = tls;
    return c;
}
bool stream_secure(stream_t *c)
{
    CHECK(!c->tls);
    c->tls = true;
    return true;
}
int stream_read(stream_t *c, void *data, size_t n)
{
    CHECK(!c->closed);
    if (n > c->left)
        n = c->left;
    if (n > 7)
        n = 7;
    if (!n)
        return 0;
    memcpy(data, c->bytes, n);
    c->bytes += n;
    c->left -= n;
    return (int)n;
}
bool stream_write(stream_t *c, const void *data, size_t n)
{
    CHECK(!c->closed);
    if (!c->tls)
        CHECK(n == 10 && !memcmp(data, "AUTH TLS\r\n", 10));
    size_t before = strlen(wire);
    if (before + n >= sizeof wire)
        return false;
    memcpy(wire + before, data, n);
    wire[before + n] = 0;
    return true;
}
void stream_close(stream_t *c)
{
    CHECK(!c->closed);
    c->closed = true;
}
transfer_t *file_start(const char *name, bool upload, uint32_t size)
{
    CHECK(eq(name, "a.txt"));
    CHECK_EQ(size, 3);
    memset(&transfer, 0, sizeof transfer);
    transfer.upload = upload;
    if (upload)
        strcpy(transfer.bytes, "abc");
    return &transfer;
}
bool file_piece(transfer_t *f, void *data, size_t n)
{
    CHECK(f->n + n <= 3);
    if (f->upload)
        memcpy(data, f->bytes + f->n, n);
    else
        memcpy(f->bytes + f->n, data, n);
    f->n += n;
    return true;
}
bool file_end(transfer_t *f, bool commit)
{
    CHECK(f == &transfer);
    committed = commit;
    return commit;
}
static void profile(const char *ini)
{
    snprintf(config, sizeof config, "[profile]\nname=Test\n%s", ini);
}
static int run(const char *app, const char *action, const char *request, bool portal)
{
    char *in = strdup(request);
    direct_t d = {
        .app = app, .action = action, .portal = portal, .input = in, .out = out, .limit = limit};
    memset(out, 0, sizeof out);
    last[0] = wire[0] = 0;
    calls = opens = 0;
    posted = committed = false;
    int r = direct_run(&d);
    free(in);
    CHECK(r < 0 || (size_t)r <= limit);
    for (int i = 0; i < opens; i++)
        CHECK(sockets[i].closed);
    return r;
}
static void settings(void)
{
    offline = true;
    CHECK_EQ(run("notes", "settings", "", true), OS_DENIED);
    CHECK_EQ(run("mail", "list", "", false), OS_UNCONFIGURED);
    profile("host=mail.test\nuser=u\npassword=test=abc");
    CHECK(run("mail", "settings", "", true) > 0);
    CHECK(!strstr(out, "password") && !strstr(out, "abc"));
    CHECK_EQ(run("mail", "list", "", false), OS_OFFLINE);
    CHECK(run("mail", "settings", "", false) < 0);
    CHECK_EQ(run("news", "save", "[profile]\nname=A\nurl=http://unsafe.test", true), OS_DENIED);
    CHECK_EQ(run("github", "save", "[profile]\nname=A\nrepo=../x", true), OS_DENIED);
    CHECK_EQ(run("mail", "save", "[profile]\nname=x\nhost=a\nuser=u\npassword=b\nhost=c", true),
             OS_DENIED);
    CHECK_EQ(run("mail", "save", config, true), 0);
    CHECK(strstr(saved, "password=test=abc"));
    CHECK_EQ(run("mail", "save",
                 "[profile]\nname=Renamed\nhost=mail.test\nuser=u\npassword=\nkeep=0", true),
             0);
    CHECK(strstr(saved, "password=test=abc") && !strstr(saved, "keep="));
    CHECK_EQ(run("mail", "save", "[profile]\nname=New\nhost=other.test\nuser=u\npassword=\nkeep=0",
                 true),
             OS_CHANGED);
    CHECK_EQ(run("mail", "save",
                 "[profile]\nname=New\nhost=mail.test\nsmtp=other.test\nuser=u\npassword=\nkeep=0",
                 true),
             OS_CHANGED);
    CHECK_EQ(
        run("mail", "save", "[profile]\nname=New\nhost=mail.test\nuser=v\npassword=\nkeep=0", true),
        OS_CHANGED);
    CHECK_EQ(run("mail", "save", "", true), 0);
    CHECK(!*saved);
    profile("host=mini.test\nuser=u\npassword=p\npin=bad");
    CHECK_EQ(run("ssh", "hosts", "", false), OS_UNCONFIGURED);
    profile("host=mini.test\nuser=u\npassword=p\npin=SHA256:"
            "0123456789012345678901234567890123456789012");
    CHECK(run("ssh", "hosts", "", false) > 0);
    CHECK(eq(out, "Test\tmini.test\n"));
    offline = false;
    CHECK_EQ(run("ssh", "exec", "1\nhostname", true), OS_DENIED);
    CHECK_EQ(run("ssh", "exec", "0\nhostname", true), 5);
    CHECK_EQ(number("65536", 65535), -1);
    CHECK_EQ(number("3", 2), -1);
    CHECK_EQ(number("-1", 8), -1);
    CHECK_EQ(number("", 8), -1);
}
static void github(void)
{
    profile("repo=owner/repo\ntoken=private\nactions=1");
    char large[9000];
    memset(large, 'z', sizeof large - 1);
    large[sizeof large - 1] = 0;
    char data[10000];
    snprintf(data, sizeof data,
             "[{\"number\":42,\"id\":111,\"user\":{\"login\":\"ola\"},"
             "\"arbitrarily_long_key_that_is_ignored_entirely\":\"%s\",\"title\":\"Raz\\ndwa\","
             "\"pull_request\":{},\"updated_at\":\"2026-03-15T08:13:00Z\"}]",
             large);
    replies[0] = data;
    replies[1] = "{\"workflow_runs\":[{\"id\":814,\"name\":\"CI\",\"actor\":{\"login\":\"dev\"},"
                 "\"head_branch\":\"main\"}]}";
    CHECK(run("github", "list", "0", false) > 0);
    CHECK(strstr(out, "owner/repo\tp\tRaz dwa\t#42\t42\t@ola\t08:13\n"));
    CHECK(strstr(out, "owner/repo\tx\tCI\tmain\t814\t@dev\t"));
    CHECK(!strstr(last, "private") && !strstr(out, "private"));
    replies[0] = "{\"body\":\"Details\",\"comments\":2}";
    replies[1] = "[{\"user\":{\"login\":\"ola\"},\"body\":\"OK\"}]";
    CHECK(run("github", "read", "0\tp\t42", true) > 0);
    CHECK(eq(out, "Details\n\n@ola\nOK"));
    replies[0] =
        "[{\"filename\":\"file.c\",\"additions\":1,\"deletions\":2,\"patch\":\"-a\\n+b\"}]";
    CHECK(run("github", "diff", "0\tp\t42", false) > 0);
    CHECK(eq(out, "file.c\t+1\t−2\n-a\n+b"));
    CHECK_EQ(run("github", "diff", "0\tp\t42?path", true), OS_DENIED);
    CHECK_EQ(calls, 0);
    replies[0] = "[{\"number\":1";
    CHECK_EQ(run("github", "list", "0", false), OS_FAILED_REQUEST);
}
static void nami(void)
{
    profile("url=https://music.test/base/\nuser=first last\npassword=secret");
    CHECK(run("nami", "servers", "", false) > 0);
    CHECK(eq(out, "Test\tSubsonic\n"));
    replies[0] = "{\"subsonic-response\":{\"status\":\"ok\",\"albumList2\":{\"album\":[{\"id\":\"a&"
                 "b\",\"name\":\"Mierzeja\",\"artist\":\"Pola\",\"year\":2026}]}}}";
    CHECK(run("nami", "albums", "0\t1", true) > 0);
    CHECK(eq(out, "a&b\tMierzeja\tPola\t2026\n"));
    CHECK(strstr(last, "/base/rest/getAlbumList2.view?") && strstr(last, "offset=20"));
    replies[0] = "{\"subsonic-response\":{\"status\":\"ok\",\"album\":{\"artist\":\"Pola\","
                 "\"coverArt\":\"abc\",\"song\":[{\"id\":\"e/"
                 "1\",\"title\":\"Pierwszy\",\"duration\":123},{\"id\":2,\"title\":\"Drugi\","
                 "\"duration\":32}]}}}";
    CHECK(run("nami", "tracks", "0\ta&b", false) > 0);
    CHECK(strstr(last, "id=a%26b"));
    CHECK(strstr(out, "&id=e%2F1") && !strstr(out, "secret"));
    CHECK(run("nami", "tracks", "0\ta&b\t0", true) > 0);
    CHECK(eq(out, "Pierwszy\t123\te/1\nDrugi\t32\t2\n"));
    CHECK_EQ(run("nami", "tracks", "0\ta&b\t1", true), 0);
    CHECK_EQ(run("nami", "play", "0\ta&b\t0\t1", true), 0);
    CHECK(played);
    CHECK(!out[0]);
    CHECK_EQ(run("nami", "play", "0\ta&b\t0\t1", false), OS_DENIED);
    replies[1] = "jpg";
    CHECK_EQ(run("nami", "cover", "0\ta&b", true), 18432);
    CHECK(strstr(last, "getCoverArt.view") && strstr(last, "&id=abc&size=96"));
    replies[0] = "{\"subsonic-response\":{\"status\":\"failed\"}}";
    CHECK_EQ(run("nami", "albums", "0\t0", true), OS_DENIED);
}
static void feeds(void)
{
    profile("url=https://example.test/rss\n[profile]\nname=Atom\nurl=https://example.test/atom");
    replies[0] =
        "<rss><channel><item><title>A &amp; B</title><description><![CDATA[<em>Treść</em> "
        "wpisu]]></description><pubDate>Mon, 11 May 2026 10:42:00</pubDate></item></channel></rss>";
    replies[1] = "<feed><entry><title>News</title><summary>Test</"
                 "summary><updated>2026-09-10T07:24:00</updated></entry></feed>";
    CHECK(run("news", "list", "", false) > 0);
    CHECK(eq(out, "Test\tA & B\t10:42\tTreść wpisu\nAtom\tNews\t07:24\tTest\n"));
    limit = 8;
    CHECK_EQ(run("news", "list", "", true), 0);
    limit = OS_RESPONSE_MAX;
    replies[0] = "<html></html>";
    replies[1] = NULL;
    CHECK_EQ(run("news", "list", "", false), OS_FAILED_REQUEST);
}
#define ID "1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef"
static void docker(void)
{
    profile("host=docker.test");
    replies[0] =
        "[{\"Id\":\"" ID "\",\"Names\":[\"/db\"],\"State\":\"running\",\"Image\":\"postgres\"}]";
    CHECK(run("docker", "list", "0\n", true) > 0);
    CHECK(eq(out, ID "\tdb\trunning\tpostgres\n"));
    CHECK_EQ(run("docker", "stop", "0\n" ID, false), OS_DENIED);
    CHECK_EQ(calls, 0);
    profile("host=docker.test\ncontrol=1");
    CHECK_EQ(run("docker", "restart", "0\n" ID, true), 0);
    CHECK(posted && strstr(last, "/restart"));
    CHECK_EQ(run("docker", "restart", "0\n../x", true), OS_DENIED);
    replies[0] = "log line\n";
    CHECK(run("docker", "logs", "0\n" ID, true) > 0);
    CHECK(eq(out, "log line\n"));
}
#define IMAP                                                                                       \
    "* OK hello\r\nA OK login\r\n* 1 EXISTS\r\n* OK [UIDVALIDITY 72] ready\r\nA OK selected\r\n"
static void mail(void)
{
    profile("host=mail.test\nuser=user@example.test\npassword=p");
    const char *headers = "From: =?UTF-8?Q?Ola_Mazur?= <ola@example.test>\r\nSubject: "
                          "=?UTF-8?B?VGVzdA==?=\r\nDate: Fri, 10 Mar 2026 11:21:49 +0100\r\n\r\n";
    char s[1500];
    snprintf(s, sizeof s,
             IMAP "* 1 FETCH (UID 8 FLAGS (\\Flagged) BODY[HEADER] {%zu}\r\n%s)\r\nA OK end\r\n",
             strlen(headers), headers);
    transcript(0, s);
    CHECK(run("mail", "list", "", false) > 0);
    CHECK(eq(out, "Ola Mazur\tTest\t11:21\tu*\tola@example.test\t72:8\n"));
    CHECK(strstr(wire, "BODY.PEEK[HEADER.FIELDS"));
    /* Both lines fit individually. Concatenating them into one line loses the UID. */
    snprintf(s, sizeof s,
             IMAP "* 1 FETCH (FLAGS (\\Flagged %0968d) BODY[HEADER] {%zu}\r\n%s"
                  " UID 1234567890)\r\nA OK end\r\n",
             0, strlen(headers), headers);
    transcript(0, s);
    CHECK(run("mail", "list", "", true) > 0);
    CHECK(eq(out, "Ola Mazur\tTest\t11:21\tu*\tola@example.test\t72:1234567890\n"));
    const char *body =
        "Content-Type: multipart/alternative; boundary=\"abc\"\r\n\r\n--abc\r\nContent-Type: "
        "text/plain\r\nContent-Transfer-Encoding: "
        "quoted-printable\r\n\r\nCze=C5=9B=C4=87\r\n--abc--\r\n";
    snprintf(s, sizeof s, IMAP "* 1 FETCH (UID 8 BODY[]<0> {%zu}\r\n%s)\r\nA OK end\r\n",
             strlen(body), body);
    transcript(0, s);
    CHECK(run("mail", "read", "72:8", true) > 0);
    CHECK(eq(out, "Cześć\n"));
    transcript(0, IMAP);
    CHECK_EQ(run("mail", "read", "71:8", false), OS_CHANGED);
    transcript(0, IMAP "A OK stored\r\n");
    CHECK_EQ(run("mail", "star", "72:8\t1", true), 0);
    CHECK(strstr(wire, "UID STORE 8 +FLAGS.SILENT"));
    CHECK_EQ(run("mail", "send", "to@example.test\tHi\t\nBody", true), OS_DENIED);
    profile("host=mail.test\nsmtp=mail.test\nsend=1\nuser=user@example.test\npassword=p");
    CHECK_EQ(run("mail", "send", "to@example.test\rBcc:x\tHi\t\nBody", true), OS_DENIED);
    CHECK_EQ(opens, 0);
    transcript(0, "220 ready\r\n250-AUTH LOGIN\r\n250 hello\r\n334 u\r\n334 p\r\n235 ok\r\n250 "
                  "ok\r\n250 ok\r\n354 send\r\n250 sent\r\n");
    CHECK_EQ(run("mail", "send", "to@example.test\tHi\t\nBody", true), 0);
    CHECK(strstr(wire, "RCPT TO:<to@example.test>\r\nDATA\r\n") &&
          strstr(wire, "Qm9keQ==\r\n.\r\n"));
}
#define HELLO                                                                                      \
    "220 Hello\r\n234 AUTH TLS\r\n331 password\r\n230 OK\r\n200 0\r\n200 protected\r\n200 "        \
    "type\r\n250 cwd\r\n"
#define PASSIVE "229 passive (|||61234|)\r\n150 open\r\n226 done\r\n"
static void ftp(void)
{
    profile("host=ftp.test\nuser=u\npassword=p");
    CHECK_EQ(run("ftp", "get", "0\n../accounts/mail.ini\n3", true), OS_DENIED);
    CHECK_EQ(run("ftp", "put", "0\na.txt\n3", true), OS_DENIED);
    CHECK_EQ(opens, 0);
    transcript(0, HELLO PASSIVE);
    transcript(1, "type=dir; docs\r\ntype=file;size=3; a.txt\r\ntype=file; ../a\r\n");
    CHECK(run("ftp", "list", "0\n", true) > 0);
    CHECK(eq(out, "docs\tdir\t0\na.txt\tfile\t3\n"));
    transcript(0, HELLO "213 3\r\n" PASSIVE);
    transcript(1, "abc");
    CHECK_EQ(run("ftp", "get", "0\na.txt\n3", false), 0);
    CHECK(committed && eq(transfer.bytes, "abc"));
    transcript(0, HELLO "213 3\r\n" PASSIVE);
    transcript(1, "ab");
    CHECK_EQ(run("ftp", "get", "0\na.txt\n3", false), OS_FAILED_REQUEST);
    CHECK(!committed);
    profile("host=ftp.test\nuser=u\npassword=p\nupload=1");
    transcript(0, HELLO "550 missing\r\n" PASSIVE "550 missing\r\n350 ready\r\n250 renamed\r\n");
    transcript(1, "");
    CHECK_EQ(run("ftp", "put", "0\na.txt\n3", false), 0);
    CHECK(committed && strstr(wire, "RNTO a.txt"));
}
int main(void)
{
    settings();
    github();
    nami();
    feeds();
    docker();
    mail();
    ftp();
    TEST_END();
}
