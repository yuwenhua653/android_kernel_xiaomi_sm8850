# Myron v62 candidate

Keep the v61 kernel and external WLAN drivers paired. Enable I2C_QCOM_GENI
and I2C_MYRON_QUP4_NFC as built-ins in addition to the v61 release config.
Keep QCOM_GPI_DMA modular, I2C_CHARDEV off and the same signed module list.
Retain the CDSP diagnostic hold.

* CNSS can request a bounded wake during PCIe time synchronization.
  The MHI controller accepts the vote on an active transport only, waits
  outside pm_lock and drops its vote on timeout. A transport failure after
  acquisition needs a paired software release with no register access.
  The separate panic trace operation remains unsupported on this backend.
* The NFC controller has its own QUP4 SE2 transport. Check the parent,
  endpoint, clock and DMA assignments before registering it. Touch keeps
  GPII 0. The receiver on SE3 remains disabled in the phone profile.
* The gauge refreshes an expired sample on the freezable queue after thaw.
  No additional timer wakes a sleeping phone. The retry limit is unchanged.

Run the host driver suite with a merged board, then the CNSS capability
tests in the modules tree. Check the signed MHI exports against CNSS imports
for both DRV operations, mhi_device_get_active_atomic and
mhi_device_put_no_access. Check the GPI module revision and NFC bus in all
eight board variants. Boot and hardware validation are pending.

During connected standby verify actual WoW mode, PF58 counts, PCIe aborts,
screen-off uptime, wake reasons, post-wake traffic and charge counter changes.
Verify touch, I2C adapter 21, the NXP device node and HAL registration.
Treat force-wake failures, NFC startup retries and discharge as separate
observations until the device traces establish a connection.
