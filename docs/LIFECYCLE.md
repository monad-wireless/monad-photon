# Lifecycle — what is finished, what is not

Honest status, so nobody flashes this expecting more than it does.

## Completeness

| Piece | State | Verified how |
|---|---|---|
| Builds for the host | **done** | `test/host/build.sh`, `-Wall -Wextra -Werror`, clean |
| ATMN command surface | **done** | exercised in the host harness |
| Illuminator state machine | **done** | MP command sequence checked, in order |
| Duty-cycle guard | **done** | refusal path exercised |
| Register sweep / dump / diff | **done** | output feeds `regdiff.py` end to end |
| Analysis discriminator | **done** | finds a planted register, rejects a counter |
| Builds for the target | **NOT verified** | needs Realtek ASDK-6.4.1, not installed here |
| Runs on hardware | **NOT verified** | never flashed |
| Real MP command behaviour | **NOT verified** | the driver is a blob; syntax comes from AN0004 |
| Per-packet airtime | **estimate** | duty guard is indicative until measured |
| Achievable cadence | **unknown** | two ioctls per packet at 200 Hz is a lot |
| Antenna RF switch | **not driven** | see `HARDWARE.md` |
| BLE alongside MP mode | **unknown** | shared PA and antenna, PTA may not arbitrate in a test mode |

So: the logic is tested, the radio is not. Everything below the "NOT verified"
line is a bench task, not a coding task.

## There is no capture path, and there should not be

The Photon 2 **cannot report CSI**. It has no channel-estimate path in any
Realtek SDK for this family. See the README for how that was established.

Consequences, stated plainly because they keep coming up:

- **No SD card is needed.** There is no measurement stream to store. The board
  produces text — register dumps, watch lines, command replies — measured in
  kilobytes.
- **A USB serial console is the whole data path**, and it is sufficient.
- If a register hunt ever finds a channel estimate, the storage question
  reopens. Until then it is answered.

The SD-card question belongs to the **ESP32-C5**, which does report CSI.

## Lifecycle of one bench session

```
  configure            edit src/monad_config.h — role, channel, rate, cadence
      |
  host check           ./test/host/build.sh          (catches typos, no board)
      |
  overlay              ./integration/apply.sh        (idempotent, revertible)
      |
  build                make mp_image2_ns             (NOT image2_ns)
      |
  flash                SWD, 10-pin micro JTAG
      |
  record               monad-knowledge device rec    (Ctrl-C to finish)
      |
  analyse              python3 tools/regdiff.py candidates --static ... --moving ...
      |
  write down           including a negative result — see REGISTER-HUNT.md
```

Nothing in this chain is scheduled, automatic, or networked. That is
deliberate: it is a bench instrument, driven by a person.

## Recording, on a laptop

The host tooling lives in the main repo, not here, because it serves every
bench device:

```bash
monad-knowledge device ls                 # what is plugged in
monad-knowledge device rec                # auto-detect, record, Ctrl-C
monad-knowledge device rec --seconds 60   # bounded run
```

Output lands in a timestamped directory under `[devices].capture_dir` with
`console.log` (verbatim, what `regdiff.py` reads), a timestamped sibling, and
`meta.json`.

## Retirement conditions

Retire the **illuminator** if a paired run shows it does not beat the current
injector on delivered frame cadence. That is the only thing it exists to do.

Retire the **regprobe** when the register hunt finishes — either it finds a
channel estimate, or `REGISTER-HUNT.md` step 5 records that it did not. A
half-searched address space is the outcome to avoid.

Retire the **whole repo** if Realtek confirms the marketing page is right and
`RTL872xD` really does have a CSI path. Then the boards become receivers and
this becomes the wrong tool.
