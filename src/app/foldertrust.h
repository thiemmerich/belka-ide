#pragma once

#include <QString>

namespace belka::app {

enum class TrustStep { None, TypeOne, MoveDown, Confirm };

TrustStep nextTrustStep(const QString& screenText);

}
