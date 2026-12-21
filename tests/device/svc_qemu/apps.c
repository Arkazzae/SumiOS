/* QEMU only: the job layer and stand-ins for News, Nami, Mail, FTP and
 * chat. See apps.h. The accounts and the chat settings name only test
 * hosts that the runner's resolver points at its own servers, with
 * made-up users and passwords. */
#include "apps.h"
#include <string.h>
#include "fiber.h"
#include "freertos/task.h"
#include "svc/net.h"
#include "svc/tasks.h"
#include "../../components/system/src/direct/direct.h"
#include "../../components/system/src/files.h"
#include "system/services.h"
#include "svc/svc.h"
#include "sumios/system.h"

enum { OUT = 18432, DEADLINE = 60000 };

static struct {
    direct_t d;
    char input[256];
    char out[OUT + 1] __attribute__((aligned(4)));
    char app[16], action[24];
    uint32_t start;
    int result;
    bool running;
} job;

/* As connect.c: the job's 60 s, counted on fiber time. */
bool interrupted(void)
{
    return s3_fiber_now() - job.start >= DEADLINE;
}

/* Wi-Fi is the service link here. svc/system.c's stand-in reports it. */
int network_ready(void)
{
    return svc_net_online() ? 0 : OS_OFFLINE;
}

static void run(void *arg)
{
    (void)arg;
    job.start = s3_fiber_now();
    job.result = direct_run(&job.d);
    job.running = false;
    vTaskDelete(NULL);
}

bool app_job_start(const char *app, const char *action, const char *input, unsigned limit, bool portal)
{
    if (job.running || limit > OUT || strlen(input) >= sizeof job.input || strlen(app) >= sizeof job.app ||
        strlen(action) >= sizeof job.action)
        return false;
    strcpy(job.app, app);
    strcpy(job.action, action);
    strcpy(job.input, input);
    memset(job.out, 0, sizeof job.out);
    job.d = (direct_t){.app = job.app, .action = job.action, .input = job.input, .out = job.out,
                       .limit = limit, .portal = portal};
    job.running = true;
    /* The release asks for 14,336 bytes. The pool's slot is the limit here. */
    if (xTaskCreatePinnedToCore(run, "services", SVC_TASK_STACK, NULL, 3, NULL, 0) == pdPASS)
        return true;
    job.running = false;
    return false;
}

bool app_job_running(void)
{
    return job.running;
}

int app_job_result(void)
{
    return job.result;
}

const char *app_job_out(void)
{
    return job.out;
}

/* ---- The card's accounts folder ------------------------------------------ */

static const char news_ini[] = "[profile]\nname=Tech\nurl=https://news.example.test/rss\n"
                               "[profile]\nname=Atom\nurl=https://news.example.test/atom.xml\n";
static const char nami_ini[] = "[profile]\nname=Home\nurl=https://music.example.test\n"
                               "user=anna\npassword=sesame\n";
static const char mail_ini[] = "[profile]\nname=Home\nhost=mail.example.test\nsmtp=smtp.example.test\n"
                               "user=reader@example.test\npassword=letter-box\nsend=1\n";
static const char ftp_ini[] = "[profile]\nname=Files\nhost=ftp.example.test\nuser=files\n"
                              "password=file-box\nroot=/pub\nupload=1\n";

int profile_load(const char *file, char *out, size_t cap)
{
    const char *text = !strcmp(file, "news.ini")   ? news_ini
                       : !strcmp(file, "nami.ini") ? nami_ini
                       : !strcmp(file, "mail.ini") ? mail_ini
                       : !strcmp(file, "ftp.ini")  ? ftp_ini
                                                   : NULL;
    size_t n = text ? strlen(text) : 0;
    if (!text || n >= cap)
        return -1;
    memcpy(out, text, n + 1);
    return (int)n;
}

bool profile_store(const char *id, const char *contents)
{
    (void)id;
    (void)contents;
    return false;
}

/* ---- The player ------------------------------------------------------------ */

static app_played_t played;

int music_command(const char *action, const os_track_t *tracks, int count, int first, direct_t *d)
{
    (void)d;
    if (!tracks)
        return eq(action, "state") ? 0 : OS_CHANGED;
    played.count = count;
    played.first = first;
    if (first >= 0 && first < count) {
        size_t n = strnlen(tracks[first].title, sizeof played.title - 1);
        memcpy(played.title, tracks[first].title, n);
        played.title[n] = 0;
        n = strnlen(tracks[first].source, sizeof played.source - 1);
        memcpy(played.source, tracks[first].source, n);
        played.source[n] = 0;
    }
    return 0;
}

const app_played_t *app_played(void)
{
    return &played;
}

/* ---- The chat settings file and the foreground app ------------------------- */

bool files_chat(char *out, size_t capacity)
{
    static const char config[] = "url=https://chat.example.test/v1/chat\nmodel=demo-1\nkey=test-key";
    if (sizeof config > capacity)
        return false;
    memcpy(out, config, sizeof config);
    return true;
}

bool app_is_chat(void)
{
    return true;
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
