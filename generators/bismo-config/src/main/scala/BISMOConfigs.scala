package bismoconfig

import bismo._
import fpgatidbits._
import fpgatidbits.dma.GenericMemoryMasterPort
import fpgatidbits.ocm.OCMRequest

object BISMOConfigs {
  // BISMO variables
  val dpaDimLHS = 8;
  val dpaDimRHS = 8
  val dpaDimCommon = 64;
  val lhsEntriesPerMem = 128;
  val rhsEntriesPerMem = 128;
  val cmdQueueEntries = 256
  // fetch read bursts: 8 beats x 8 B = 64 B = one cache line. Set to 1 for
  // the old single-beat behaviour. Software FETCH_SIZEALIGN must be >= this.
  val fetchBurstBeats = 8
  val bismoInitParams = new BitSerialMatMulParams(
    dpaDimLHS = dpaDimLHS,
    dpaDimRHS = dpaDimRHS,
    dpaDimCommon = dpaDimCommon,
    lhsEntriesPerMem = lhsEntriesPerMem,
    rhsEntriesPerMem = rhsEntriesPerMem,
    // TODO make seperate for FPGA
    mrp = fpgatidbits.PlatformWrapper.PYNQZ1Params.toMemReqParams(),
    cmdQueueEntries = cmdQueueEntries,
    fetchBurstBeats = fetchBurstBeats
  )

  // AXI
  val beatBytes = 8
  val numTlTxns = 256

  val addrBits = 32
  val dataBits = 64
  val idBits = 6
}
