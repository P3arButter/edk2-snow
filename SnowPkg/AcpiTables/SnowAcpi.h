/** @file
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef SNOW_ACPI_H_
#define SNOW_ACPI_H_

#include <IndustryStandard/Acpi.h>

#define SNOW_ACPI_HEADER(Signature, Type, Revision) {             \
    Signature, sizeof (Type), Revision, 0,                        \
    { 'G', 'O', 'O', 'G', 'L', 'E' },                             \
    SIGNATURE_64 ('S', 'N', 'O', 'W', ' ', ' ', ' ', ' '),        \
    1, SIGNATURE_32 ('S', 'N', 'O', 'W'), 1                       \
  }

#endif
