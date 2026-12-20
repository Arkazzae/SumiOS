#pragma once

/* The Remote package owns one RMT transmission at a time. */
enum s3_ir_state { IR_IDLE, IR_BUSY, IR_SENT, IR_ERROR };
enum s3_ir_state s3_ir_poll(void);
void s3_ir_close(void);
