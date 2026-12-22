/* Presses every kind of key in an app from docs/guides, twice, the second time with what it saved.
 * The sanitizers watch. tests/test_docs.py builds it with -DAPP=app_<id>. */
#include "stage/stage.h"
#include "test.h"

extern const os_app_t APP;
#ifdef APP_NETWORK
#include "network.h"
#endif

int main(void)
{
    static const unsigned keys[] = {OS_KEY_ENTER, ' ', OS_KEY_LEFT, OS_KEY_LEFT, OS_KEY_DELETE,
                                    OS_KEY_RIGHT, OS_KEY_UP, OS_KEY_DOWN, OS_KEY_TAB,
                                    OS_KEY_BACKSPACE, OS_KEY_ENTER};
    for (int language = 0; language < 2; language++) {
        stage_language(language ? "pl" : "en");
#ifdef APP_NETWORK
        /* An answer, then none: the computer is offline. */
        stage_declares(app_network, sizeof app_network);
        stage_http_text(200, "application/json", "{\"rates\":{\"PLN\":4.2512}}");
#endif
        stage_open(&APP);
#ifdef APP_NETWORK
        CHECK(stage_http_sent(NULL));
#endif
        if (stage_typing())
            stage_type("Za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87 g");
        for (unsigned i = 0; i < sizeof keys / sizeof *keys; i++) {
            stage_press(keys[i], stage_typing() ? OS_FN : 0);
            stage_wait(500);
        }
        stage_hold(OS_KEY_BACKSPACE, 3000);
        stage_wait(200000);
        CHECK(stage_drawn() > 1);
        stage_press(OS_KEY_ESC, 0);
        CHECK(!stage_is_open());
    }
    TEST_END();
}
