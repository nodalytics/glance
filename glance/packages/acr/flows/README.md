# ACR flows

Popup-robust, template-anchored control scripts for the ACR Poker desktop client
(see `core/include/flow.h`). Each flow is a JSON array of steps run by the
`FlowRunner` over glance's own control backend:

```
glance flow acr:spin            # run a registered flow by package:name
glance flow flows/login-to-spin.json [TEMPLATE-DIR]
```

**Host-touching steps are gated** (a flow is untrusted — packages install from
anywhere). The CLI fails closed unless you opt in per value:
`{"type_secret":"NAME"}` needs `--allow-secret NAME` and `{"launch":"PATH"}` needs
`--allow-launch PATH`. So the login flows (`table`, `tournament`, `spin`,
`cheap-tournament`) run as, e.g.:

```
glance flow acr:spin \
  --allow-secret ACR_EMAIL,ACR_PASSWORD \
  --allow-launch "C:\\ACR Poker\\ACRPoker.exe" \
  --threshold 0.15
```

The lobby-relative flows (`spin-register`, `sng`, `rebuy`, `reset`, …) touch no
secret/launch and need no `--allow-*`. **Threshold:** the live Win32 run matched
templates harvested from VNC captures at `--threshold 0.15` (the default is 0.08);
start there and tune per flow. Login needs **Tab** from the email to the password
field (a click on the password field does not move focus) — the login flows already
do this.

**Why flows (not fixed click-lists):** every `click`/`wait_for`/`dismiss`
targets a **template found in a live grab**, not a blind coordinate. An occluding
banner makes a target "not present" (the step waits) instead of misclicking, and
`dismiss` (click-if-present-**else-skip**) clears an overlay only when it's
actually on screen. Build robustness by (a) opening scenario flows with
`clear-popups` steps and (b) gating every screen transition on a `wait_for`
anchor.

Grabs are whole-desktop; coordinates and `area` hints below assume the
**maximized 1280×800** client (same as the mappings). `type_secret` values
(`ACR_EMAIL`, `ACR_PASSWORD`) are resolved at run time from the environment and
never stored in the flow file.

## Registered flows (`glance-package.json`)

| name            | file                      | purpose |
|-----------------|---------------------------|---------|
| `table`         | login-to-table.json       | launch → login → open a cash table (observe) |
| `tournament`    | login-to-tournament.json  | launch → login → open a tournament window |
| `spin`          | login-to-spin.json        | launch → login → register a **$0.25 SPINZ** (hyper 3-max) → maximized table |
| `spin-register` | register-spin.json        | from the lobby (already logged in): register a $0.25 SPINZ → maximized table |
| `clear-popups`  | clear-popups.json         | **robustness**: dismiss every known overlay (all `dismiss`; safe to run anytime) |
| `reconnect`     | reconnect.json            | after a disconnect / sit-out: reconnect, "I Am Back", sit in, post blind |
| `maximize`      | maximize-table.json       | maximize a windowed table via its title-bar button |
| `buy-in`        | buy-in-cash.json          | open a cash table and complete the buy-in dialog (max) |
| `leave`         | leave-table.json          | close the table + confirm leave/forfeit → back to lobby |
| `logout`        | logout.json               | account menu → log out → back to the welcome/login screen |
| `cheap-tournament`          | login-to-cheap-tournament.json | launch → login → Tournaments tab → **sort by buy-in** → register the cheapest MTT |
| `cheap-tournament-register` | register-cheap-tournament.json | from the lobby (already logged in): register the cheapest MTT |
| `sng`                       | register-sng.json              | from the lobby: Sit & Go tab → sort by buy-in → register the cheapest SNG → maximized table |
| `omaha`                     | omaha.json                     | from the lobby: cash tab → Omaha/PLO filter → open a table |
| `observe`                   | observe.json                   | from the lobby: open a cash table to **watch** (close any buy-in dialog) |
| `device-verify`             | device-verify.json             | **robustness**: after login, wait through the new-device email verification gate (up to 5 min) |
| `rebuy`                     | rebuy.json                     | **robustness**: take a tournament rebuy / add-on if offered (all `dismiss`; safe anytime) |
| `top-up`                    | top-up.json                    | cash table: top the stack back up to full (add chips) |
| `sit-out`                   | sit-out.json                   | table: sit out the next hand |
| `unregister`                | unregister.json                | Tournaments → Registered → unregister from a pending event |
| `reset`                     | reset-to-lobby.json            | **robustness**: dismiss everything, close the table, return to the lobby (recovery) |
| `sit-in`                    | sit-in.json                    | table: voluntarily sit back in (vs `reconnect`, which is after a drop) |
| `late-register`             | late-register.json             | Tournaments → **Running** filter → register into a live MTT (handles the late-reg confirm) |

The SPINZ register sequence (`spin`, `spin-register`) mirrors the steps run by
hand this session: SPINZ tab (~733,167) → $0.25 tile (pre-selected) → REGISTER
(~607,621) → confirm "charged $0.25" (~554,422) → table opens → title-bar
maximize (~1037,40). Those raw coordinates are the calibration reference for the
templates below.

## Template checklist (capture these into the flow TEMPLATE-DIR)

Flows reference templates by filename; they are **not yet captured** (same as the
original `table`/`tournament` flows). Capture each as a tight crop from a live
maximized 1280×800 client, then calibrate thresholds with
`glance flow … --threshold T`.

Login / lobby: `welcome.png`, `login_button.png`, `lobby_anchor.png`,
`promo_close.png`, `announce_close.png`.

SPINZ: `spinz_tab.png`, `spinz_anchor.png`, `buyin_025.png`,
`register_button.png`, `register_confirm.png`, `confirm_register.png`.

Cash: `cash_games_tab.png`, `cash_list_anchor.png`, `eye.png`/`cash_eye.png`,
`buyin_dialog.png`, `buyin_max.png`, `buyin_confirm.png`.

Tournament (MTT): `tournaments_tab.png`, `tourney_list_anchor.png`,
`buyin_column.png` (the Buy-in column header — clicked twice to sort **ascending**,
so the cheapest is the top row), `tourney_row_cheapest.png` (top row after the
sort), `tourney_register.png`, `tourney_register_confirm.png`, `registered_ok.png`,
`tourney_window_anchor.png`.

Sit & Go: `sng_tab.png`, `sng_list_anchor.png`, `sng_row_cheapest.png`,
`sng_register.png`, `sng_register_confirm.png` (reuses `buyin_column.png`,
`confirm_register.png`, `registered_ok.png`).

**Picking the cheapest** (`cheap-tournament`, `sng`): rather than hard-coding a
game, the flow clicks the Buy-in column header to sort ascending and takes the top
row — so it always registers the cheapest currently-open event. (Floor seen this
session: no sub-$1 MTT; cheapest joinable SNG ~$6.60; SPINZ $0.25 is the overall
cheapest game.)

Table / window chrome: `table_anchor.png`, `table_titlebar.png`,
`table_maximize.png`, `table_close.png`.

Reconnect / sit-out: `reconnect_ok.png`, `i_am_back.png`, `sit_in.png`,
`post_blind_ok.png`, `leave_confirm.png`, `forfeit_ok.png`.

Popups (for `clear-popups`): `update_later.png`, `bonus_close.png`,
`survey_close.png`, `deposit_close.png`, `blinds_ok.png`, `generic_ok.png`,
`generic_close.png`.

Logout: `account_menu.png`, `account_menu_open.png`, `logout_item.png`,
`logout_confirm.png`.

New-device verify (`device-verify`): `verify_resend.png`, `verify_continue.png`.
glance **cannot** read the email code — this flow dismisses the verify dialog if a
"continue" button appears and otherwise waits (long) for the lobby while you clear
the code out-of-band. Matches the known ACR gate: auto-login works but a new device
needs a one-time email verification.

Rebuy / add-on (`rebuy`): `rebuy_prompt.png`, `rebuy_yes.png`,
`rebuy_confirm.png`, `addon_yes.png` (reuses `post_blind_ok.png`).

Top-up (`top-up`): `topup_prompt_yes.png`, `add_chips.png`, `topup_dialog.png`,
`topup_max.png`, `topup_confirm.png`.

Sit-out (`sit-out`): `sit_out_next.png`, `sit_out_confirm.png`.

Omaha / observe: `omaha_filter.png`, `buyin_dialog_close.png` (reuse
`cash_games_tab.png`, `cash_list_anchor.png`, `eye.png`, `table_anchor.png`,
`table_maximize.png`).

Unregister (`unregister`): `registered_filter.png`, `tourney_row_registered.png`,
`unregister_button.png`, `unregister_confirm.png`, `unregistered_ok.png`.

Sit-in (`sit-in`): reuses `sit_in.png`, `i_am_back.png`, `post_blind_ok.png`.

Late-register (`late-register`): `running_filter.png`, `late_reg_confirm.png`
(reuses the MTT register templates).

Candidate source frames for cutting these live in the gitignored
`.secrets/vm_captures/` (login, lobby, SPINZ register, table, "I Am Back",
reconnect, maximize states captured this session).
