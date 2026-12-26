#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "stage/stage.h"
#include "test.h"
#include "units.h"

extern const os_app_t app_calculator;

static void clear(void)
{
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_is_open());
}

/* The saved tape without the version byte and the line being typed. */
static size_t saved(char *tape)
{
    char value[1024];
    size_t size = os_load("tape", value, sizeof value);
    CHECK(size >= 66 && size <= 1024);
    memcpy(tape, value + 66, size - 66);
    return size - 66;
}

/* The line as it is saved, after typing `keys` into an empty one. */
static const char *line_after(const char *keys)
{
    static char value[1024];
    stage_type(keys);
    stage_close();
    os_load("tape", value, sizeof value);
    stage_open(&app_calculator);
    if (value[1])
        clear();
    return value + 1;
}

/* The answer to `keys`, as + after it writes it into the line. */
static const char *answer(const char *keys)
{
    static char text[80];
    stage_type(keys);
    stage_type("\n");
    strcpy(text, line_after("+"));
    if (*text)
        text[strlen(text) - 1] = 0;
    return text;
}

/* Says what came out when it is not what was wanted. */
static bool same(const char *got, const char *want)
{
    if (strcmp(got, want))
        printf("got %s, want %s\n", got, want);
    return !strcmp(got, want);
}

/* As answer(), with the keys of the Russian layout. */
static const char *answer_ru(const char *keys)
{
    const char *end = keys + strlen(keys);
    for (uint32_t c; (c = gfx_utf8(&keys, end));)
        stage_press(c, 0);
    return answer("");
}

/* Units in Cyrillic, and the answers in Russian. */
static void russian(void)
{
    stage_forget();
    stage_language("ru");
    stage_open(&app_calculator);
    CHECK(same(answer_ru("5 км в мили"), "3.10685596119 мили"));
    CHECK(same(answer_ru("10 кг в фунты"), "22.0462262185 фунты"));
    CHECK(same(answer_ru("5 миль"), "8.04672 км"));
    CHECK(same(answer_ru("5,5 КМ в м"), "5500 м"));
    CHECK(same(answer_ru("2х3"), "6"));
    CHECK(same(answer_ru("6 футов 2 дюйма в см"), "187.96 см"));
    CHECK(same(answer_ru("100 км/ч в м/с"), "27.7777777778 м/с"));
    CHECK(same(answer_ru("6 соток в м2"), "600 м²"));
    CHECK(same(answer_ru("1 ГБ в МБ"), "1000 МБ"));
    CHECK(same(answer_ru("8 Мбит в МБ"), "1 МБ"));
    CHECK(same(answer_ru("8 мб в кбит"), "64000 Кбит"));
    CHECK(same(answer_ru("20 С в Ф"), "68"));
    CHECK(same(answer_ru("90 с в мин"), "1.5 мин"));
    CHECK(same(answer_ru("1 атм в ммртст"), "759.999891726 мм\u00A0рт\u00A0ст"));
    CHECK(same(answer_ru("1 лс в Вт"), "735.49875 Вт"));
    CHECK(same(answer_ru("1 кВтч в МДж"), "3.6 МДж"));
    CHECK(same(answer_ru("2 ч 30 мин в мин"), "150 мин"));
    CHECK(same(answer_ru("5 km to мили"), "3.10685596119 мили"));
    /* The tape says the unit in Russian, and reads the same in another language. */
    stage_close();
    stage_forget();
    stage_open(&app_calculator);
    stage_type("5 km\n760 mmHg\n");
    stage_close();
    char tape[1024];
    const char lines[] = "5 km в мили\000760 mmHg в бар\000";
    CHECK_EQ(saved(tape), sizeof lines - 1);
    CHECK(!memcmp(tape, lines, sizeof lines - 1));
    stage_language("en");
    stage_open(&app_calculator);
    CHECK(same(line_after("+"), "1.01325014435 bar+"));
    stage_close();
    /* Every name is read as its own unit, as its first name is written into lines. */
    stage_language("ru");
    stage_open(&app_calculator);
    for (int u = 0; u < UNIT_COUNT; u++) {
        char line[80];
        int kind = UNITS[u].kind, other = u && UNITS[u - 1].kind == kind ? u - 1 : u + 1;
        for (const char *name = UNITS[u].ru; name; name = strchr(name, ' ')) {
            name += *name == ' ';
            snprintf(line, sizeof line, "300 %.*s в %.*s", (int)strcspn(name, " "), name,
                     (int)strcspn(UNITS[other].names, " "), UNITS[other].names);
            double base = 300 * UNITS[u].size + UNITS[u].zero;
            double want = (base - UNITS[other].zero) / UNITS[other].size;
            double got = strtod(answer_ru(line), NULL);
            if (!(fabs(got - want) <= fabs(want) * 1e-9)) {
                printf("%s is %g, want %g\n", line, got, want);
                test_failures++;
            }
        }
    }
    stage_close();
}

/* Keys people press, a few at a time, in any order. */
static void random_lines(void)
{
    static const unsigned keys[] = {
        '0',        '1',       '2',         '5',          '9',        '.',
        ',',        '+',       '-',         '*',          '/',        '^',
        '%',        '(',       ')',         ' ',          'x',        'k',
        'm',        'M',       'g',         'G',          'b',        'B',
        'i',        'I',       'n',         'o',          't',        'a',
        'C',        0x15B,     0x142,       0xF3,         0x119,      0x43A,
        0x43C,      0x432,     0x41C,       0x445,        OS_KEY_BACKSPACE,
        OS_KEY_TAB, OS_KEY_UP, OS_KEY_DOWN, OS_KEY_ENTER, OS_KEY_ESC,
    };
    const size_t count = sizeof keys / sizeof *keys;
    stage_random(7);
    for (int i = 0; i < 4000; i++) {
        if (!stage_is_open())
            stage_open(&app_calculator);
        stage_press(keys[os_random() % count], 0);
    }
    /* Saved tapes from a stranger, cut anywhere, with words in them. */
    stage_close();
    for (int i = 0; i < 300; i++) {
        char value[1024] = {1};
        size_t size = 66 + os_random() % 40;
        for (size_t j = 66; j < size; j++)
            value[j] = os_random() % 4
                           ? "0123456789.+-*/^%() kmMgiIntoC\xC3\xB3\xC5"[os_random() % 33]
                           : 0;
        for (size_t j = 1; j < 66; j++)
            value[j] = os_random() % 3 ? "0123456789.+- km\xC3\xB3"[os_random() % 18] : 0;
        os_save("tape", value, size);
        stage_open(&app_calculator);
        stage_type("1 mi\t");
        stage_close();
    }
    stage_open(&app_calculator);
}

static void units(void)
{
    stage_forget();
    stage_language("pl");
    stage_open(&app_calculator);
    /* A word that is not a unit yet, and the longest name after a result. */
    stage_type("5 kilom\n");
    CHECK(stage_picture("missing-unit-pl"));
    clear();
    stage_type("30 ml");
    CHECK(stage_picture("fluid-ounces-pl"));
    clear();
    /* The result follows the line in a unit that suits the language. Tab lists the others. */
    stage_type("103.33x1.23\n5 mil");
    CHECK(stage_picture("mile-pl"));
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("units-pl"));

    /* The unit chosen in the list is the one for this kind from now on. */
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("yards-pl"));
    stage_type("\n");
    stage_close();
    stage_open(&app_calculator);
    CHECK(same(answer("2 km"), "2187.22659668 yd"));
    /* The longest names, at the end of a list that moves along. */
    stage_type("1 l");
    stage_press(OS_KEY_TAB, 0);
    for (int i = 0; i < 8; i++)
        stage_press(OS_KEY_DOWN, 0);
    CHECK(stage_picture("volume-pl"));
    stage_press(OS_KEY_ESC, 0);
    clear();
    stage_close();

    /* The tape keeps the unit of each result, so the line means the same later. */
    char tape[1024];
    const char lines[] = "103.33*1.23\0005 mil na yd\0002 km na yd\000";
    CHECK_EQ(saved(tape), sizeof lines - 1);
    CHECK(!memcmp(tape, lines, sizeof lines - 1));
    stage_forget();
    stage_language("en");
    stage_open(&app_calculator);
    stage_type("-500 F\n");
    CHECK(stage_picture("absolute-zero"));
    clear();

    /* The number can be a whole calculation, and units add up. */
    stage_type("5 ft 11 in");
    CHECK(stage_picture("feet-inches"));
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("length"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("feet-inches"));
    clear();
    stage_type("(3+4)*2 km+3 mi");
    CHECK(stage_picture("sum"));
    clear();
    stage_type("-40 C\n7 GB");
    stage_press(OS_KEY_TAB, 0);
    for (int i = 0; i < 6; i++)
        stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_TAB, 0);
    clear();

    /* Factors that are exact by definition come out exact. */
    CHECK(same(answer("5 mi to km"), "8.04672 km"));
    CHECK(same(answer("5 mile in km"), "8.04672 km"));
    CHECK(same(answer("2 mile na m"), "3218.688 m"));
    CHECK(same(answer("1760 yd to mi"), "1 mi"));
    CHECK(same(answer("16 oz to lb"), "1 lb"));
    CHECK(same(answer("1 lb to g"), "453.59237 g"));
    CHECK(same(answer("1 gal to l"), "3.785411784 l"));
    CHECK(same(answer("128 floz to gal"), "1 gal"));
    CHECK(same(answer("0 C to F"), "32"));
    CHECK(same(answer("(-40) F to C"), "(-40)"));
    CHECK(same(answer("100 C to K"), "373.15"));
    CHECK(same(answer("0 K to F"), "(-459.67)"));
    CHECK(same(answer("1 GiB to MB"), "1073.741824 MB"));
    CHECK(same(answer("8 Mb to MB"), "1 MB"));
    CHECK(same(answer("1 KB to b"), "8000 b"));
    CHECK(same(answer("90 min to h"), "1.5 h"));
    CHECK(same(answer("1 yr to d"), "365.25 d"));
    CHECK(same(answer("180 deg to rad"), "3.14159265359 rad"));
    CHECK(same(answer("1 turn to grad"), "400 grad"));
    CHECK(same(answer("1 atm to hPa"), "1013.25 hPa"));
    CHECK(same(answer("1 psi to Pa"), "6894.75729317 Pa"));
    CHECK(same(answer("1 hp to W"), "745.699871582 W"));
    CHECK(same(answer("1 KM to W"), "735.49875 W"));
    CHECK(same(answer("1 kcal to kJ"), "4.184 kJ"));
    CHECK(same(answer("1 kWh to MJ"), "3.6 MJ"));
    CHECK(same(answer("1 acre to m2"), "4046.8564224 m²"));
    CHECK(same(answer("1 ha to a"), "100 a"));
    CHECK(same(answer("1 kn to km/h"), "1.852 km/h"));
    CHECK(same(answer("1 mph to km/h"), "1.609344 km/h"));
    CHECK(same(answer("36 km/h to m/s"), "10 m/s"));
    CHECK(same(answer("1 m3 to l"), "1000 l"));

    /* Without a target, the other system in a size that reads well. */
    CHECK(same(answer("5 km"), "3.10685596119 mi"));
    CHECK(same(answer("5 mi"), "8.04672 km"));
    CHECK(same(answer("6 ft"), "1.8288 m"));
    CHECK(same(answer("2 in"), "5.08 cm"));
    /* Not in yards, decagrams, ares or gradians, unless somebody asks. */
    CHECK(same(answer("1.8 m"), "5.90551181102 ft"));
    CHECK(same(answer("1 lb"), "453.59237 g"));
    CHECK(same(answer("1 acre"), "4046.8564224 m²"));
    CHECK(same(answer("45 deg"), "0.785398163397 rad"));
    CHECK(same(answer("100 yd"), "91.44 m"));
    CHECK(same(answer("200 g"), "7.05479238992 oz"));
    CHECK(same(answer("100 km/h"), "62.1371192237 mph"));
    CHECK(same(answer("20 C"), "68"));
    CHECK(same(answer("300 K"), "80.33"));
    CHECK(same(answer("2 GB"), "1.86264514923 GiB"));
    CHECK(same(answer("90 min"), "1.5 h"));
    CHECK(same(answer("2 bar"), "29.007547546 psi"));
    CHECK(same(answer("10 kn"), "11.5077944802 mph"));

    /* Names in both languages and their forms, case where it does not matter. */
    CHECK(same(answer("3 stopy to cale"), "36 in"));
    CHECK(same(answer("1 milę na jardy"), "1760 yd"));
    CHECK(same(answer("5 KILOMETRÓW to m"), "5000 m"));
    CHECK(same(answer("5 Mb to kb"), "5000 kb"));
    CHECK(same(answer("5 mb to kb"), "40000 kb"));
    CHECK(same(answer("5 KM to W"), "3677.49375 W"));
    CHECK(same(answer("5 Km to m"), "5000 m"));
    CHECK(same(answer("5 km-500 m to m"), "4500 m"));
    CHECK(same(answer("2 h 30 min to min"), "150 min"));

    /* What can never become complete is not taken. */
    CHECK(same(line_after("5k"), "5 k"));
    CHECK(same(line_after("5 ft11"), "5 ft 11"));
    CHECK(same(line_after("5 +3"), "5+3"));
    CHECK(same(line_after("2x3"), "2*3"));
    CHECK(same(line_after("5 km+3 kg"), "5 km+3 k"));
    CHECK(same(line_after("5 km*"), "5 km"));
    CHECK(same(line_after("20 C+"), "20 C"));
    CHECK(same(line_after("5 km to kg"), "5 km to k"));
    CHECK(same(line_after("5  km"), "5 km"));
    CHECK(same(line_after("5 km\b\b"), "5"));
    CHECK(same(line_after("5 stóp\b"), "5 stó"));
    CHECK(same(line_after("inf"), ""));
    CHECK(same(line_after("5 inf"), "5 in"));
    CHECK(same(line_after("5 STÓP"), "5 STÓP"));
    CHECK(same(answer("200 km+10% to km"), "220 km"));
    CHECK(same(line_after("200 km+10% m"), "200 km+10% "));
    stage_type("10^307 kg\t");
    for (int i = 0; i < 8; i++)
        stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ESC, 0);
    clear();

    /* The unit of the answer goes on with plus and minus. */
    CHECK(same(line_after("3 ft\n-1"), "91.44 cm-1"));
    CHECK(same(line_after("3 ft\n*2"), "91.44*2"));
    CHECK(same(line_after("20 C\n+1"), "68+1"));

    /* A unit chosen in the list takes the place of one named in the line. */
    stage_type("5 mi to km");
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(same(answer(""), "8046.72 m"));

    /* A broken choice of units means starting fresh. */
    stage_close();
    os_save("units", "\1\377\377\377\377\377\377\377\377\377\377\377\377", 13);
    stage_open(&app_calculator);
    CHECK(same(answer("5 km"), "3.10685596119 mi"));
    /* A tape saved before there were units loads as it was. */
    stage_close();
    char old[66 + 8] = {1, '1', '0', '3', '.', '3', '3', '*', '1', '.', '2', '3'};
    memcpy(old + 66, "1240/12", 8);
    os_save("tape", old, sizeof old);
    stage_open(&app_calculator);
    CHECK(stage_picture("tape"));
    random_lines();
    stage_close();
}

int main(void)
{
    stage_open(&app_calculator);
    CHECK(stage_typing());
    CHECK(stage_picture("empty"));

    /* The result follows the line, and Enter moves it up. */
    stage_type("1240/12\n103.33x1.23");
    CHECK(stage_picture("tape"));

    /* An unfinished line keeps the last result it had, dimmed. Enter says what is missing. */
    clear();
    stage_type("12*");
    CHECK(stage_picture("unfinished"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("missing"));
    /* Another operator replaces the last one, a second point is not taken. */
    stage_type("/+3..5");
    CHECK(stage_picture("replaced"));

    /* Twelve digits are enough for 0.1 + 0.2 to be 0.3. An operator goes on from the result. */
    clear();
    stage_type("0,1+0,2\n");
    CHECK(stage_picture("point-three"));
    stage_type("*1000000");
    CHECK(stage_picture("continued"));

    /* Long results get smaller type, then fewer digits, then E notation. */
    clear();
    stage_type("123456789x9");
    CHECK(stage_picture("smaller"));
    /* A digit after a finished line starts a new one. */
    stage_type("\n2/3");
    CHECK(stage_picture("thirds"));
    clear();
    stage_type("9^30");
    CHECK(stage_picture("e-notation"));

    /* Precedence, a negative result, and a percentage of what comes before it. */
    clear();
    stage_type("2+3x4^2-60\n200+10%");
    CHECK(stage_picture("percent"));

    /* Errors are said in words after Enter. */
    clear();
    stage_type("7/(2-2)\n");
    CHECK(stage_picture("division-by-zero"));
    clear();
    stage_type("10^400\n");
    CHECK(stage_picture("too-large"));
    clear();
    stage_type("(-8)^0.5\n");
    CHECK(stage_picture("not-real"));

    /* Up brings back earlier lines, Down returns to what was being typed. */
    clear();
    stage_type("5");
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_UP, 0);
    CHECK(stage_picture("recalled"));
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);

    /* A long line shows its end. */
    stage_type("(1+2+3+4+5+6+7+8+9+10+11+12+13+14+15+16+17+18+19)/1.5");
    CHECK(stage_picture("long"));
    for (int i = 0; i < 4; i++)
        stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("long-erased"));

    /* Closing keeps the tape and the line. */
    stage_close();
    stage_open(&app_calculator);
    CHECK(stage_picture("long-erased"));

    /* Esc clears the line, and on an empty line leaves. */
    clear();
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());

    /* The tape keeps as many lines as fit in one saved value, the newest. */
    char tape[1024];
    const char lines[] = "1240/12\0000.1+0.2\000123456789*9\0002+3*4^2-60\0005";
    CHECK_EQ(saved(tape), sizeof lines);
    CHECK(!memcmp(tape, lines, sizeof lines));
    stage_open(&app_calculator);
    for (int i = 0; i < 100; i++)
        stage_type("1234567+7654321\n");
    stage_close();
    size_t size = saved(tape);
    CHECK(size > 1024 - 66 - 16 && size <= 1024 - 66);
    CHECK(!memcmp(tape, "1234567+7654321", 16));

    /* A broken saved value means starting fresh. */
    char bad[70] = {1};
    memcpy(bad + 66, "1+", 3);
    os_save("tape", bad, sizeof bad);
    stage_open(&app_calculator);
    CHECK(stage_picture("empty"));
    stage_close();
    os_save("tape", "\2", 1);
    stage_open(&app_calculator);
    CHECK(stage_picture("empty"));
    stage_close();
    units();
    russian();
    TEST_END();
}
