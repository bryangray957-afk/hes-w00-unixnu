"""HES UEFI generation. Historical probes stay out of the daily import tree."""

import re
from pathlib import Path

TEMPLATES = Path(__file__).resolve().with_name("templates")
DAILY_STAGES = frozenset((110, 111, 112, 114, 115, 116, 117, 118, 126, 135, 136, 139, 153))


def fragment(name):
    return (TEMPLATES / name).read_text()


def selected_stages(env):
    return {
        int(match[1])
        for key, value in env.items()
        if value == "1" and (match := re.fullmatch(r"HES_D([0-9]+)", key))
    }


def validate_profile(env):
    if not __debug__:
        raise RuntimeError("UEFI input checks require Python assertions")
    stages = selected_stages(env)
    if env.get("HES_DAILY") == "1":
        extra = stages - DAILY_STAGES
        if extra or env.get("HES_UFS_D46") == "1":
            raise ValueError(f"Historical UEFI probe in daily build: {sorted(extra)}")
        if env.get("HES_UFS_D47") != "1":
            raise ValueError("Daily UEFI requires the selected UFS handoff")
    return stages
