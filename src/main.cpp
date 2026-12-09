// SPDX-License-Identifier: GPL-2.0-or-later
#include "roundedcornerseffect.h"

namespace KWin
{

KWIN_EFFECT_FACTORY_SUPPORTED(RoundedCornersEffect,
                              "metadata.json",
                              return RoundedCornersEffect::supported();)

} // namespace KWin

#include "main.moc"
