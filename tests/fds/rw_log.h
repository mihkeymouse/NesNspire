// tests/fds/rw_log.h: src/K6502_rw.h with every write to a register ($2000-$5FFF) told to the test first.
// The Disk System tests compile the core with -include of this file; a program's writes and those of the
// BIOS routines done in C (which go the same way, K6502_BusWrite) are then one list that can be compared
// with what a real BIOS writes. tests/fds/machine.h has the list.
#ifndef FDS_RW_LOG_H_INCLUDED
#define FDS_RW_LOG_H_INCLUDED

#ifdef __cplusplus
void fds_log_write( unsigned wAddr, unsigned byData );

#include "../../src/K6502.h"
#define K6502_Write K6502_WriteUnlogged
#include "../../src/K6502_rw.h"
#undef K6502_Write

static inline void K6502_Write( WORD wAddr, BYTE byData )
{
  if ( wAddr >= 0x2000 && wAddr < 0x6000 )
    fds_log_write( wAddr, byData );
  K6502_WriteUnlogged( wAddr, byData );
}
#endif

#endif
