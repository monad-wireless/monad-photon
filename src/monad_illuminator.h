#ifndef MONAD_ILLUMINATOR_H
#define MONAD_ILLUMINATOR_H

/* Start the illuminator task. Returns 0 if the task was created. */
int monad_illum_start(void);

/* Ask the illuminator to stop after the current burst. */
void monad_illum_stop(void);

/* Print the configured cadence and its computed duty cycle. */
void monad_illum_report(void);

#endif /* MONAD_ILLUMINATOR_H */
