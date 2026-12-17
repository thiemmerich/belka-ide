#include "review/reviewsession.h"

#include <QSignalSpy>
#include <QTest>

namespace belka::review {

class TstReviewSession : public QObject {
    Q_OBJECT

private slots:
    void keepsCommentsSortedByFileAndLine();
    void rejectsEmptyBody();
    void removeAndCount();
    void emitsChangedForPane();
    void buildsAgentPrompt();
    void buildsPullRequestComments();
};

void TstReviewSession::keepsCommentsSortedByFileAndLine()
{
    ReviewSession session;
    session.add(QStringLiteral("p1"), QStringLiteral("src/b.cpp"), 4, QStringLiteral("  int b;  "), QStringLiteral("c1"));
    session.add(QStringLiteral("p1"), QStringLiteral("src/a.cpp"), 9, QStringLiteral("x"), QStringLiteral("c2"));
    session.add(QStringLiteral("p1"), QStringLiteral("src/a.cpp"), 2, QStringLiteral("y"), QStringLiteral("c3"));

    const QList<ReviewComment> all = session.comments(QStringLiteral("p1"));
    QCOMPARE(all.size(), 3);
    QCOMPARE(all.at(0).file, QStringLiteral("src/a.cpp"));
    QCOMPARE(all.at(0).line, 2);
    QCOMPARE(all.at(1).line, 9);
    QCOMPARE(all.at(2).file, QStringLiteral("src/b.cpp"));

    const QList<ReviewComment> onA = session.commentsForFile(QStringLiteral("p1"), QStringLiteral("src/a.cpp"));
    QCOMPARE(onA.size(), 2);
    QCOMPARE(onA.at(0).body, QStringLiteral("c3"));
    QCOMPARE(onA.at(1).body, QStringLiteral("c2"));

    QVERIFY(session.comments(QStringLiteral("other")).isEmpty());
}

void TstReviewSession::rejectsEmptyBody()
{
    ReviewSession session;
    QCOMPARE(session.add(QStringLiteral("p1"), QStringLiteral("a.cpp"), 0, {}, QStringLiteral("   ")), 0);
    QCOMPARE(session.count(QStringLiteral("p1")), 0);
}

void TstReviewSession::removeAndCount()
{
    ReviewSession session;
    const int first = session.add(QStringLiteral("p1"), QStringLiteral("a.cpp"), 0, {}, QStringLiteral("um"));
    session.add(QStringLiteral("p1"), QStringLiteral("a.cpp"), 1, {}, QStringLiteral("dois"));
    QCOMPARE(session.count(QStringLiteral("p1")), 2);

    QVERIFY(session.remove(first));
    QCOMPARE(session.count(QStringLiteral("p1")), 1);
    QVERIFY(!session.remove(first));
    QVERIFY(!session.remove(999));
}

void TstReviewSession::emitsChangedForPane()
{
    ReviewSession session;
    QSignalSpy spy(&session, &ReviewSession::changed);

    const int id = session.add(QStringLiteral("p1"), QStringLiteral("a.cpp"), 0, {}, QStringLiteral("um"));
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().at(0).toString(), QStringLiteral("p1"));

    session.remove(id);
    QCOMPARE(spy.count(), 2);

    session.add(QStringLiteral("p2"), QStringLiteral("a.cpp"), 0, {}, QStringLiteral("dois"));
    session.clear(QStringLiteral("p2"));
    QCOMPARE(spy.count(), 4);
    QCOMPARE(spy.last().at(0).toString(), QStringLiteral("p2"));
    QCOMPARE(session.count(QStringLiteral("p2")), 0);
}

void TstReviewSession::buildsAgentPrompt()
{
    ReviewSession session;
    QVERIFY(session.agentPrompt(QStringLiteral("p1")).isEmpty());

    session.add(QStringLiteral("p1"), QStringLiteral("src/b.cpp"), 4, QStringLiteral("  int b;  "),
                QStringLiteral("Renomeie b."));
    session.add(QStringLiteral("p1"), QStringLiteral("src/a.cpp"), 0, QStringLiteral("return 0;"),
                QStringLiteral("Falta teste."));

    const QString expected = QStringLiteral(
        "Code review. Fix the points below and tell me when you are done.\n"
        "\n"
        "1. src/a.cpp:1\n"
        "   > return 0;\n"
        "   Falta teste.\n"
        "\n"
        "2. src/b.cpp:5\n"
        "   > int b;\n"
        "   Renomeie b.");
    QCOMPARE(session.agentPrompt(QStringLiteral("p1")), expected);
}

void TstReviewSession::buildsPullRequestComments()
{
    ReviewSession session;
    session.add(QStringLiteral("p1"), QStringLiteral("src/b.cpp"), 4, {}, QStringLiteral("segundo"));
    session.add(QStringLiteral("p1"), QStringLiteral("src/a.cpp"), 0, {}, QStringLiteral("primeiro"));

    const QList<PullRequestComment> comments = session.pullRequestComments(QStringLiteral("p1"));
    QCOMPARE(comments.size(), 2);
    QCOMPARE(comments.at(0).path, QStringLiteral("src/a.cpp"));
    QCOMPARE(comments.at(0).line, 1);
    QCOMPARE(comments.at(0).side, QStringLiteral("RIGHT"));
    QCOMPARE(comments.at(0).body, QStringLiteral("primeiro"));
    QCOMPARE(comments.at(1).line, 5);
}

}

QTEST_GUILESS_MAIN(belka::review::TstReviewSession)
#include "tst_reviewsession.moc"
