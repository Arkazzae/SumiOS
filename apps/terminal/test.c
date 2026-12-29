/* Exercise the parser and the card with the same state and size the real app uses, then the
 * keyboard and pictures through the stand-in system. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stage/stage.h"
#include "terminal.h"
#include "test.h"
#include "text.h"
#include "words.h"

static terminal_t t;

static void reset(void)
{
    term_cancel(&t);
    memset(&t, 0, sizeof t);
    app_terminal.open(&t, 0);
}

static void drain(void)
{
    for (int i = 0; i < 2048 && (t.file || t.folder); i++)
        term_step(&t);
    CHECK(!t.file && !t.folder);
}

static void run(const char *command, int status, const char *last)
{
    t.used = 0;
    strcpy(t.input, command);
    term_run(&t);
    drain();
    if (t.status != status || (last && (!t.used || strcmp(last, t.output[t.last].text)))) {
        printf("%s: got %d and '%s', want %d and '%s'\n", command, t.status,
               t.used ? t.output[t.last].text : "", status, last ? last : "");
        CHECK(false);
    }
}

static void complete(const char *in, const char *want)
{
    strcpy(t.input, in);
    t.cursor = (int)strlen(t.input);
    term_complete(&t);
    drain();
    CHECK(!strcmp(t.input, want));
    CHECK_EQ(t.cursor, strlen(want));
}

static void press(unsigned code, unsigned held)
{
    os_key_t k = {.code = (uint16_t)code, .held = (uint8_t)held, .kind = OS_PRESS};
    app_terminal.key(&t, &k, 0);
}

static void commands(void)
{
    reset();
    run("pwd", 0, "/");
    run("echo \"a|b\" 'c $PWD' d\\ e", 0, "a|b c $PWD d e");
    run("echo 'error", 2, "sh: Syntax error");
    run("echo $?", 0, "2");
    run("echo a || wc", 2, "sh: Syntax error");
    run("|echo a", 2, "sh: Syntax error");
    run("ls |", 2, "sh: Syntax error");
    run("ls|head|head|head|wc", 2, "sh: Syntax error");
    run("echo f > todo", 2, "sh: Syntax error");
    run("rm todo", 127, "rm: command not found");
    run("echo $?", 0, "127");
    run("false", 1, NULL);
    run("true", 0, NULL);
    run("uname -s", 0, "SumiOS");
    run("date", 0, "2026-12-17 14:05:00");
    run("df", 0, NULL);
    run("basename /ab/cd///", 0, "cd");
    run("dirname /ab///cd/", 0, "/ab");
    run("dirname /cd", 0, "/");
    run("cd folder\\ one", 0, NULL);
    run("pwd", 0, "/folder one");
    run("cd ./nested//", 0, NULL);
    run("pwd", 0, "/folder one/nested");
    run("cat '../długi plik.txt'", 0, "Zażółć");
    run("cd ..", 0, NULL);
    run("echo \"$PWD\"", 0, "/folder one");
    run("cd /", 0, NULL);
    run("cd -", 0, "/folder one");
    run("cd ../../../../", 0, NULL);
    run("pwd", 0, "/");
    run("cd todo", 1, NULL);
    run("pwd", 0, "/");
    run("cat ~//./todo", 0, "last");
    run("cat /", 1, "/: Is a directory");
    run("ls | grep '^'", 1, NULL);
    run("ls | grep -v todo | wc -l", 0, "1");
    run("ls -A | wc -l", 0, "3");
    run("ls -a | wc -l", 0, "5");
    run("ls | grep folder", 0, "folder one");
    run("cat todo | grep -in test", 0, "3:test twice");
    run("cat todo|grep -i test|head -n 1|wc -w", 0, "2");
    run("head -n0 todo | wc", 0, "0 0 0");
    run("head -n -2 todo", 1, "head: See help syntax");
    run("head -2 todo", 0, "other");
    run("tail -n2 todo | head -1", 0, "test twice");
    run("tail -n 0 todo | wc -l", 0, "0");
    run("tail todo | wc", 0, "3 6 31");
    run("grep -n TEST todo | grep -n once", 0, "1:1:TEST once");
    run("wc todo", 0, "3 6 31");
    run("wc -l todo", 0, "3");
    run("echo -n one | wc -l", 0, "0");
    run("echo -n one | grep one | wc -l", 0, "1");
    run("echo one | wc -l", 0, "1");
    run("cat todo | grep -v once | wc -w", 0, "4");
    run("grep -i missing todo", 1, NULL);
    run("grep test todo | nope", 1, NULL);
    run("echo a | grep a | grep a | grep a", 0, "a");
    CHECK(!strcmp(stage_file_text("/todo"), "TEST once\nother\ntest twice\nlast"));
}

static void editing(void)
{
    reset();
    complete("gr", "grep ");
    complete("cat to", "cat todo ");
    complete("cd fo", "cd folder\\ one/");
    complete("cat 'folder one/d", "cat folder\\ one/długi\\ plik.txt ");
    complete("ls | gr", "ls | grep ");
    complete("cd to", "cd to");
    complete("cat .", "cat .hidden ");
    complete("cat no", "cat no");
    press('u', OS_CTRL);
    CHECK(!*t.input);
    press('e', 0);
    press('c', 0);
    press('h', 0);
    press(OS_KEY_TAB, 0);
    press(0x0142, OS_ALT);
    press('a', 0);
    press(OS_KEY_LEFT, OS_FN);
    press(OS_KEY_BACKSPACE, 0);
    CHECK(!strcmp(t.input, "echo a"));
    press('a', OS_CTRL);
    press('f', OS_CTRL);
    press('e', OS_CTRL);
    press('w', OS_CTRL);
    CHECK(!strcmp(t.input, "echo "));
    press('x', 0);
    press(OS_KEY_ENTER, 0);
    CHECK(!strcmp(t.output[t.last].text, "x"));
    press('d', 0);
    press(OS_KEY_UP, OS_FN);
    CHECK(!strcmp(t.input, "echo x"));
    press(OS_KEY_DOWN, OS_FN);
    CHECK(!strcmp(t.input, "d"));
    press('c', OS_CTRL);
    CHECK(!*t.input);
    for (int i = 0; i < HISTORY + 5; i++) {
        snprintf(t.input, sizeof t.input, "echo %d", i);
        press(OS_KEY_ENTER, 0);
    }
    for (int i = 0; i < HISTORY + 3; i++)
        press('p', OS_CTRL);
    CHECK_EQ(t.saved, HISTORY);
    CHECK(!strcmp(t.input, "echo 5"));
    press('l', OS_CTRL);
    CHECK_EQ(t.used, 0);
    press('u', OS_CTRL);
    for (int i = 0; i < INPUT; i++)
        press('x', 0);
    CHECK_EQ(strlen(t.input), INPUT - 1);
    press('a', OS_CTRL);
    press('k', OS_CTRL);
    CHECK(!*t.input);
}

static void large_files(void)
{
    reset();
    static char data[32000];
    for (int i = 0; i < 4000; i++)
        memcpy(data + i * 8, "one two\n", 8);
    stage_bytes("/long", data, sizeof data);
    run("cat long | wc", 0, "4000 8000 32000");
    run("tail -n 256 long | wc", 0, "256 512 2048");
    run("tail -1 long | wc", 0, "1 2 8");
    run("cat long", 0, "one two");
    CHECK_EQ(t.used, BACK);
    for (int i = 0; i < 6; i++) {
        strcpy(t.input, "cat long");
        term_run(&t);
        term_step(&t);
        CHECK(t.file);
        press('c', OS_CTRL);
        CHECK_EQ(t.status, 130);
        CHECK(!t.file);
    }
    strcpy(t.input, "cat long");
    term_run(&t);
    stage_card_in(false);
    drain();
    CHECK_EQ(t.status, 1);
    run("ls", 1, "/: No memory card");
    stage_card_in(true);
    run("head -n 1 long", 0, "one two");
    stage_bytes("/blob", "a\0b", 3);
    run("cat blob", 1, "read: Binary file");
    memset(data, 'a', sizeof data);
    stage_bytes("/huge", data, sizeof data);
    run("cat huge", 1, "read: Line over 2048 bytes");
    stage_file("/dos", "line\r\n");
    run("cat dos", 0, "line");
    run("wc -c dos", 0, "6");
    run("cat todo | wc -w", 0, "6");
}

static void translations(void)
{
    for (int pl = 0; pl <= 1; pl++) {
        stage_language(pl ? "pl" : "en");
        reset();
        CHECK_EQ(t.used, 2);
        run("help", 0, pl ? "Esc wyjdź. help keys, syntax" : "Esc exits. help keys, syntax");
        CHECK_EQ(t.used, ROWS - 1);
        run("help keys", 0, pl ? "Ctrl+C     przerwij" : "Ctrl+C     cancel");
        CHECK_EQ(t.used, ROWS - 1);
        run("help syntax", 0, pl ? "Tylko odczyt, bez > i <." : "Read-only. No redirection.");
        CHECK_EQ(t.used, ROWS - 1);
        stage_card_space(2048);
        run("df -h", 0, pl ? "Wolne 2 z 65536" : "2 free of 65536");
        CHECK_EQ(t.used, 2);
        run("df | grep free", 0, "2048 free of 67108864");
        run("help keys | grep cancel", 0, "Ctrl+C     cancel");
        run("ls |", 2, pl ? "sh: Błąd składni" : "sh: Syntax error");
        run("cat", 1, pl ? "użycie: cat plik" : "usage: cat file");
        run("cat blob", 1, pl ? "odczyt: Plik binarny" : "read: Binary file");
        run("cat huge", 1, pl ? "odczyt: Wiersz > 2048 bajtów" : "read: Line over 2048 bytes");
        CHECK_EQ(t.used, 1);
        run("wc todo", 0, "3 6 31");
        run("date", 0, "2026-12-17 14:05:00");
    }
    stage_open(&app_terminal);
    stage_type("echo ");
    stage_press(0x0142, OS_ALT);
    CHECK(stage_picture("prompt-pl"));
    stage_press('c', OS_CTRL);
    stage_type("help keys\n");
    CHECK(stage_picture("keys-pl"));
    stage_press(OS_KEY_ESC, 0);
}

/* The screen has 28 columns. A line of help that is longer would fold and push the first away. */
static void help(const char *language)
{
    stage_language(language);
    for (int id = TEXT_TITLE; id <= TEXT_SYNTAX_REDIRECT; id++) {
        if (id > TEXT_HINT && id < TEXT_OVERVIEW_FILES)
            continue;
        const char *p = text_in(language, (text_t)id), *end = p + strlen(p);
        int n = 0;
        while (p < end) {
            gfx_utf8(&p, end);
            n++;
        }
        CHECK(n <= 28);
    }
    reset();
    CHECK_EQ(t.used, 2);
    run("help", 0, text_in(language, TEXT_OVERVIEW_EXIT));
    CHECK_EQ(t.used, ROWS - 1);
    run("help keys", 0, text_in(language, TEXT_KEYS_CANCEL));
    CHECK_EQ(t.used, ROWS - 1);
    run("help syntax", 0, text_in(language, TEXT_SYNTAX_REDIRECT));
    CHECK_EQ(t.used, ROWS - 1);
}

static void russian(void)
{
    stage_language("ru");
    run("ls |", 2, "sh: Ошибка синтаксиса");
    run("cat", 1, "вызов: cat файл");

    stage_file("/Мои записи/ёлка.txt", "Ёлка и ЩИ\nдва\n");
    run("cat 'Мои записи/ёлка.txt'", 0, "два");
    run("cat Мои\\ записи/ёлка.txt | grep -i 'елка И щи'", 0, "Ёлка и ЩИ");
    run("cat Мои\\ записи/ёлка.txt | grep -i ДВА", 0, "два");
    run("cat Мои\\ записи/ёлка.txt | grep ДВА", 1, NULL);
    run("echo Р | grep -i с", 1, NULL);
    /* The text ends before the pattern, with nothing after its zero. */
    static const char *const ends[][2] = {{"ab", "abc"}, {"щ", "щи"}, {"", "a"}, {"я\xd0", "яб"}};
    for (unsigned i = 0; i < sizeof ends / sizeof *ends; i++) {
        size_t size = strlen(ends[i][0]) + 1;
        char *text = malloc(size);
        memcpy(text, ends[i][0], size);
        CHECK(!term_contains(text, ends[i][1], true));
        CHECK(term_contains(text, ends[i][0], true));
        free(text);
    }
    complete("cat Мо", "cat Мои\\ записи/");
    complete("cat Мои\\ записи/ё", "cat Мои\\ записи/ёлка.txt ");
    press('u', OS_CTRL);
    press(0x449, 0); /* щ */
    press(0x438, 0); /* и */
    press(OS_KEY_LEFT, OS_FN);
    CHECK_EQ(t.cursor, 2);
    press(OS_KEY_BACKSPACE, 0);
    CHECK(!strcmp(t.input, "и"));
}

static void pictures(bool pl)
{
    stage_language(pl ? "pl" : "en");
    stage_open(&app_terminal);
    CHECK(stage_typing());
    if (!pl)
        CHECK(stage_picture("prompt"));
    stage_type("cd folder\\ one\nls\ncat d");
    stage_press(OS_KEY_TAB, 0);
    stage_type("\n");
    if (!pl)
        CHECK(stage_picture("files"));
    stage_type("clear\ncat /todo | grep -in test\nwc -w /todo\n");
    stage_press(OS_KEY_UP, 0);
    if (!pl)
        CHECK(stage_picture("pipe"));
    stage_press('c', OS_CTRL);
    stage_type("help\n");
    CHECK(stage_picture(pl ? "help-pl" : "help"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    CHECK(!stage_typing());
}

int main(void)
{
    stage_file("/todo", "TEST once\nother\ntest twice\nlast");
    stage_file("/folder one/długi plik.txt", "Zażółć\n");
    stage_file("/folder one/nested/more", "ok");
    stage_file("/.hidden", "hidden");
    commands();
    editing();
    large_files();
    translations();
    pictures(true);
    pictures(false);
    for (int i = 0; i < LANGUAGES; i++)
        help(languages[i]);
    russian();
    TEST_END();
}
