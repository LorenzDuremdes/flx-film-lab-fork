"""The credit of the profiles that the FLX Film Lab DNG fork derives itself:
the historic stocks (the 1922 dry plates of `nbs_1922_plates` and the 1920
contact papers of `contact_papers_1920`). The fork derives them from the
published measurements that each profile's datasource names, in the profile
format of spektrafilm by Andrea Volpato and for its film model, with the
profile builders of FLX Film Lab by Felix Jablonka. Upstream's own profiles
keep upstream's credit (`profile_credits`).
"""

from __future__ import annotations

FORK = "https://github.com/LorenzDuremdes/flx-film-lab-fork"
FLX = "https://github.com/felixjablonka/flx-film-lab"
SPEKTRAFILM = "https://github.com/andreavolpato/spektrafilm"


def credit() -> dict[str, str]:
    """A fork profile's copyright, license and citation."""
    return {
        "copyright": f"Derived by the FLX Film Lab DNG fork ({FORK}) from the published measurements that the "
                     "datasource names, in the profile format of spektrafilm by Andrea Volpato "
                     f"({SPEKTRAFILM}) and for its film model, with the profile builders of FLX Film Lab by "
                     f"Felix Jablonka ({FLX}).",
        "license": "CC BY-SA 4.0 (https://creativecommons.org/licenses/by-sa/4.0/; the full text is in "
                   "profiles/LICENSE-CC-BY-SA-4.0.txt), as spektrafilm's profiles are.",
        "citation": f"FLX Film Lab DNG fork, {FORK}. Built with FLX Film Lab by Felix Jablonka, {FLX}. "
                    f"Profile format and film model: spektrafilm by Andrea Volpato, {SPEKTRAFILM}.",
    }


def apply(metadata) -> None:
    """Set a ProfileMetadata's credit fields."""
    for name, value in credit().items():
        setattr(metadata, name, value)


def apply_json(metadata: dict) -> None:
    """Set the credit fields of a profile's metadata read as JSON."""
    metadata.update(credit())
