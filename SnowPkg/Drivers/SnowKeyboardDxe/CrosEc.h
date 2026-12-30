#ifndef CROS_EC_H_
#define CROS_EC_H_

#define EC_COLUMNS  13

VOID
CrosEcInit (VOID);

/* Read the key matrix: one byte per column, one bit per row. */
EFI_STATUS
CrosEcScan (OUT UINT8 Columns[EC_COLUMNS]);

/* TRUE while the EC signals that it has keyboard data (GPX1_6, active low). */
BOOLEAN
CrosEcPending (
  VOID
  );

VOID
CrosEcStop (VOID);

#endif
