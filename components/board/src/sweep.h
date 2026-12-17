/* Where the panel's refresh is, and when it is safe to write.
 *
 * The refresh runs through our columns from left to right, and so do we, but a little slower. A picture
 * tears where one passes the other. */
#pragma once

/* Microseconds to wait before sending `columns` columns from `x`, given the line the panel reports.
 * 0 means now. After waiting, ask again: the answer is exact only when it is 0. */
int sweep_wait(int line, int x, int columns);

/* Microseconds until the refresh is at column `x` again. */
int sweep_next(int line, int x);
