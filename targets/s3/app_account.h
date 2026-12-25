#pragma once
#include <stdbool.h>

/* What the service of the open app last said of its account, which the
 * system shows over the app (account.h), or that the app asked for the
 * form. The service layer says it, and an app that closes takes it along. */
enum { S3_APP_ACCOUNT_FINE, S3_APP_ACCOUNT_MISSING, S3_APP_ACCOUNT_REFUSED, S3_APP_ACCOUNT_ASKED };
void s3_app_account(int says);
int s3_app_account_says(void);
bool s3_app_account_ask(void); /* For the app, only as it handles a key. */
bool s3_app_account_has(void); /* The app has fields for an account. */

/* Whether text is being typed in the form (account.c), so that the arrows
 * are characters: 0, or the number of the field from 1. */
unsigned s3_account_typing(void);
