# Optional: load our firmware's symbols, if the board is running monad-photon.
# Not needed for the register hunt, which works against any firmware.
#
#     arm-none-eabi-gdb -x debug/gdb/attach.gdb -x debug/gdb/symbols.gdb

# Adjust the path to the SDK you built against.
file ../ameba-rtos-d/project/realtek_amebaD_va0_example/GCC-RELEASE/project_hp/asdk/image/target_img2.axf

echo \nsymbols loaded. Useful reads:\n
echo   p/x monad_probe_last_off      -- the offset that killed the board\n
echo   p monad_illum_run             -- is the illuminator running\n
echo   p monad_mp_on                 -- is MP mode active\n
echo   bt                            -- backtrace, if it faulted\n\n
