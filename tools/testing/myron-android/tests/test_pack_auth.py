# SPDX-License-Identifier: GPL-2.0-only
"""Late consumers must not infer authentication from an old event."""
from pathlib import Path
import sys
from run import check, definitions

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[4]
base = root / "drivers/power/supply/mca"
strategy = base / "mca_strategy/strategy_charger"
fg = base / "mca_strategy/strategy_fg/mca_strategy_fg.c"
bc = base / "mca_business/business_charger/mca_business_charger.c"
drivers = definitions(fg, ["strategy_fg_check_battery_adapt_power",
                           "strategy_fg_update_auth", "strategy_fg_confirmed_auth"])
drivers += definitions(strategy / "mca_strategy_buckchg.c", ["strategy_buckchg_sync_auth"])
drivers += definitions(strategy / "mca_strategy_quickchg.c", ["mca_quick_charge_pack_ready"])
check("pack_auth", bc, ["business_charger_sync_auth"], types=drivers)
