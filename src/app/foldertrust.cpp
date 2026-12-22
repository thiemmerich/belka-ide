#include "foldertrust.h"

#include <QStringList>

namespace belka::app {

TrustStep nextTrustStep(const QString& screenText)
{
    enum class Dialog { None, Numbered, Menu };
    Dialog dialog = Dialog::None;
    TrustStep step = TrustStep::None;
    const QStringList lines = screenText.trimmed().split(QLatin1Char('\n'));
    for (const QString& line : lines) {
        const QString text = line.simplified();
        if (text == QLatin1String("Do you trust the files in this folder?")) {
            dialog = Dialog::Numbered;
            step = TrustStep::None;
        } else if (text == QLatin1String("Trust this folder?")) {
            dialog = Dialog::Menu;
            step = TrustStep::None;
        } else if (text.startsWith(QChar(0x276F))) {
            const QString option = text.mid(1).trimmed();
            step = TrustStep::None;
            if (dialog == Dialog::Numbered
                && (option == QLatin1String("1. Yes, proceed") || option == QLatin1String("2. No, exit")))
                step = TrustStep::TypeOne;
            else if (dialog == Dialog::Menu && option == QLatin1String("No, exit"))
                step = TrustStep::MoveDown;
            else if (dialog == Dialog::Menu && option == QLatin1String("Yes, I trust this folder"))
                step = TrustStep::Confirm;
        }
    }
    for (const QString& line : lines.mid(qMax<qsizetype>(0, lines.size() - 2))) {
        if (line.trimmed().startsWith(QLatin1String("enter to confirm"), Qt::CaseInsensitive))
            return step;
    }
    return TrustStep::None;
}

}
