/* QEMU only: the app the job layer and chat serve, the accounts written
 * through the private account files, the paired browser's play and a
 * stand-in for the clock. See apps.h. The accounts and the chat settings
 * name only test hosts that the runner's resolver points at its own
 * servers, with made-up users and passwords. */
#include "apps.h"
#include <string.h>
#include "fiber.h"
#include "freertos/task.h"
#include "svc/net.h"
#include "svc/settings.h"
#include "svc/tasks.h"
#include "card/files.h"
#include "card/volume.h"
#include "../../components/system/src/direct/direct.h"
#include "../../components/system/src/files.h"
#include "system/services.h"
#include "svc/svc.h"
#include "sumios/system.h"
#include "app.h"
#include "docker.h"

/* ---- The open app ---------------------------------------------------------- */

static const char *open_app;

void app_use(const char *id)
{
    open_app = id;
}

const char *app_caller(void)
{
    return open_app;
}

/* The player's owner check: "" with no app open. */
const char *s3_app_id(void)
{
    return open_app ? open_app : "";
}

void s3_app_deny(void)
{
}

bool app_is_chat(void)
{
    return open_app && !strcmp(open_app, "chat");
}

bool app_is_vpn(void)
{
    return open_app && !strcmp(open_app, "vpn");
}

/* ---- The card's private files -------------------------------------------- */

static const char news_ini[] = "[profile]\nname=Tech\nurl=https://news.example.test/rss\n"
                               "[profile]\nname=Atom\nurl=https://news.example.test/atom.xml\n";
static const char nami_ini[] = "[profile]\nname=Home\nurl=https://music.example.test\n"
                               "user=anna\npassword=sesame\n";
static const char mail_ini[] = "[profile]\nname=Home\nhost=mail.example.test\nsmtp=smtp.example.test\n"
                               "user=reader@example.test\npassword=letter-box\nsend=1\n";
static const char ftp_ini[] = "[profile]\nname=Files\nhost=ftp.example.test\nuser=files\n"
                              "password=file-box\nroot=/pub\nupload=1\n";
/* The runner's sshd: the user who runs it, its host key's pin from the
 * build (ssh_test.h), with a key. Then the same host with another pin, and
 * with a password, which an unprivileged sshd refuses. */
#include "ssh_test.h"
static const char ssh_ini[] = "[profile]\nname=Lab\nhost=ssh.example.test\nuser=" SSH_TEST_USER
                              "\nkey=" SSH_TEST_NAME "\npin=" SSH_TEST_PIN "\n"
                              "[profile]\nname=Other\nhost=ssh.example.test\nuser=" SSH_TEST_USER
                              "\nkey=" SSH_TEST_NAME "\npin=" SSH_TEST_OTHER_PIN "\n"
                              "[profile]\nname=Word\nhost=ssh.example.test\nuser=" SSH_TEST_USER
                              "\npassword=not-the-password\npin=" SSH_TEST_PIN "\n";
static const char chat_txt[] = "url=https://chat.example.test/v1/chat\nmodel=demo-1\nkey=test-key";

/* The accounts go through profile_store, as the paired browser saves
 * them. /chat.txt is written the way a computer would put it on the card,
 * through the private mode the app file calls never get. */
bool app_accounts(void)
{
    bool ok = profile_store("news", news_ini) && profile_store("nami", nami_ini) &&
              profile_store("mail", mail_ini) && profile_store("ftp", ftp_ini) &&
              accounts_ssh_put((const uint8_t[SSH_KEY])SSH_TEST_KEY) == 1 && profile_store("ssh", ssh_ini);
    volume_private = true;
    os_file_t *f = os_open("/chat.txt", OS_WRITE);
    ok = f && os_write(f, chat_txt, sizeof chat_txt - 1) && ok;
    ok = f && os_close(f) && ok;
    volume_private = false;
    s3_files_release();
    /* An app sees neither. */
    os_entry_t e;
    ok = ok && !os_look("/accounts", &e) && !os_look("/chat.txt", &e) &&
         !os_open("/accounts/news.ini", OS_READ) && !os_open("/accounts/ssh1.key", OS_READ);
    s3_files_release();
    return ok;
}

/* GitHub's and Docker's accounts. The Docker files are the build's own
 * CA, client certificate and key (docker.h, made by chain.c), written to
 * /accounts as the paired browser saves them. The daemon is the forward
 * address, as a Docker host on the LAN is usually named. */
static const char github_ini[] = "[profile]\nname=Board\nrepo=sumi-test/board\ntoken=test-token-1\nactions=1\n";
static const char docker_ini[] = "[profile]\nname=Lab\nhost=10.0.2.100\ncontrol=1\n";

static bool private_file(const char *path, const char *text)
{
    os_file_t *f = os_open(path, OS_WRITE);
    bool ok = f && os_write(f, text, strlen(text));
    return f && os_close(f) && ok;
}

bool app_github_docker_accounts(void)
{
    bool ok = profile_store("github", github_ini) && profile_store("docker", docker_ini);
    volume_private = true;
    ok = private_file("/accounts/dock1.ca", dock_ca) && private_file("/accounts/dock1.crt", dock_crt) &&
         private_file("/accounts/dock1.key", dock_key) && ok;
    volume_private = false;
    s3_files_release();
    os_entry_t e;
    ok = ok && !os_open("/accounts/dock1.key", OS_READ) && !os_look("/accounts/dock1.key", &e);
    s3_files_release();
    return ok;
}

/* /vpn/wg0.conf with this build's keys (wg_test.h, made by wg_peer), put
 * on the card as a computer would. An app sees neither the file nor its
 * folder. */
#include "wg_test.h"
bool app_vpn_profile(void)
{
    volume_private = true;
    bool ok = os_make_folder("/vpn") && private_file("/vpn/wg0.conf", WG_TEST_CONF);
    volume_private = false;
    s3_files_release();
    os_entry_t e;
    ok = ok && !os_look("/vpn", &e) && !os_open("/vpn/wg0.conf", OS_READ);
    s3_files_release();
    return ok;
}

/* ---- Play, from the paired browser ---------------------------------------- */

/* Only the paired browser may play, and the native Portal does not ask
 * yet, so this runs direct_run itself on a service task with the Portal
 * flag. Its waits stop only on cancel, as for any fiber but the job's. */
static struct {
    direct_t d;
    char input[64];
    char out[8192]; /* the track list is read into it */
    char app[8], action[8];
    int result;
    bool running;
} play;

static void run_play(void *arg)
{
    (void)arg;
    play.result = direct_run(&play.d);
    play.running = false;
    vTaskDelete(NULL);
}

bool app_play_start(const char *input)
{
    if (play.running || strlen(input) >= sizeof play.input)
        return false;
    strcpy(play.app, "nami");
    strcpy(play.action, "play");
    strcpy(play.input, input);
    play.d = (direct_t){.app = play.app, .action = play.action, .input = play.input, .out = play.out,
                        .limit = sizeof play.out - 1, .portal = true};
    play.running = true;
    if (xTaskCreatePinnedToCore(run_play, "services", SVC_TASK_STACK, NULL, 3, NULL, 0) == pdPASS)
        return true;
    play.running = false;
    return false;
}

bool app_play_running(void)
{
    return play.running;
}

int app_play_result(void)
{
    return play.result;
}

/* ---- The clock the card's directory stamps ------------------------------- */

/* UTC from svc_utc, as civil.c gives local time on the Cardputer. */
bool os_time(os_time_t *out)
{
    int64_t now = svc_utc();
    if (now <= 0)
        return false;
    int64_t days = now / 86400, second = now % 86400;
    /* Days since 1970 to a date, counting years from 1 March. */
    int64_t z = days + 719468, era = z / 146097, doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    int month = (int)(mp < 10 ? mp + 3 : mp - 9);
    *out = (os_time_t){.year = (int16_t)(yoe + era * 400 + (month <= 2)), .month = (uint8_t)month,
                       .day = (uint8_t)(doy - (153 * mp + 2) / 5 + 1), .hour = (uint8_t)(second / 3600),
                       .minute = (uint8_t)(second / 60 % 60), .second = (uint8_t)(second % 60)};
    return true;
}
