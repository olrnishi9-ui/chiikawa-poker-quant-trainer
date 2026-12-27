# Chiikawa Poker — Quant Trainer

Four-player no-limit Hold'em for the terminal. Start with 1,000 play chips.
Blinds are 5/10. The button rotates. Busted bots reload automatically.

[Jane Street's interview guide](https://www.janestreet.com/probability-markets/)
covers probability, EV and market making. Practice pricing risk in poker,
then quote a two-dice contract twice as information arrives.
[Susquehanna](https://sig.com/who-we-are/) uses strategy games in training.
Here you review the quality of a decision separately from its outcome.

This is an independent practice game.

## Build and run

    g++ -std=c++17 -O2 main.cpp -o poker
    ./poker

No third-party dependencies. On Windows run .\poker.exe.

## Controls

- At the menu press Enter to deal, t to toggle prediction mode, or m to
  make a market with paper money. Enter midpoint, full spread and size.
- During play use c to check/call, f to fold when facing a bet, r 50 to
  bet or raise to 50 total this street, or a to shove when raising is legal.
  Use c for an all-in call. Type q to exit.
- Cards use T for ten and c/d/h/s for clubs, diamonds, hearts and spades.
- Every third hand with chips left offers a 20-second drill. Enter a
  number without a % sign. Correct answers earn 10 chips. The timer is
  checked on submission. Press Enter to skip.
- After a bust, y buys 1,000 more chips. Drawdown measures the largest
  drop in session profit at hand boundaries, excluding rebuy deposits.

## Opponents

- Usagi plays loose-aggressive poker and bluffs frequently.
- Hachiware is balanced and usually raises for value.
- Chiikawa plays tight-passive poker and folds too often.

## Reading the trainer

Equity averages 3,000 random deals against live opponents, splitting ties.
Pot odds are call cost divided by the eligible pot after calling.

Call EV is expected payout minus call cost. The model assumes no future
bets and does not infer ranges from previous actions.

Decision Score is the share of positive estimated edges. Calls and folds
are compared with each other. Raises face one simulated call/fold response
per rival and are compared with the best passive alternative. Free checks
and exact ties are excluded. Small edges may be simulation noise.

Calibration compares the last estimate per hand with the actual showdown
share against those opponents, using the full deal even after a fold.

Quiz mode tracks your last submitted prediction separately. Session stats
reset on exit.
