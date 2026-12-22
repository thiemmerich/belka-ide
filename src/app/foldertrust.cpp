#include "foldertrust.h"

#include <QStringList>

namespace belka::app {

TrustStep nextTrustStep(const QString& screenText)
{
    TrustStep step = TrustStep::None;
    bool inMenu = false;
    const QStringList lines = screenText.split(QLatin1Char('\n'));
    for (const QString& line : lines) {
        const QString text = line.simplified();
        if (text.contains(QLatin1String("Do you trust the files in this folder?"))) {
            step = TrustStep::TypeOne;
            inMenu = false;
        } else if (text == QLatin1String("Trust this folder?")) {
            step = TrustStep::None;
            inMenu = true;
        } else if (inMenu && text == QStringLiteral("❯ No, exit")) {
            step = TrustStep::MoveDown;
        } else if (inMenu && text == QStringLiteral("❯ Yes, I trust this folder")) {
            step = TrustStep::Confirm;
        }
    }
    return step;
}

}
