// Contracts of EditorThumbnailPermits, the EditorMediaThumbnailDecoder actor,
// the session's thumbnail/filmstrip entry points and the filmstrip sampling
// rules (DogSCApp/EditorMediaSession.swift, EditorThumbnailPermits.swift,
// EditorTimelineFilmstrip.swift). Frames come from a scripted decoder.
#include "editor/EditorMediaSession.h"
#include "editor/TimelineFilmstrip.h"
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QSemaphore>
#include <QtConcurrent>
#include <QtTest>
#include <atomic>
using namespace dogsc;
using namespace std::chrono_literals;
namespace {
struct DecoderLog {
    std::atomic<int> created = 0, decodes = 0, running = 0, peak = 0;
    // Runs inside each decode; may block or poll the interruption.
    std::function<void(double, const std::function<bool()> &)> hook;
};
class ScriptedDecoder final : public EditorThumbnailFrameDecoder {
  public:
    ScriptedDecoder(DecoderLog &log, QSize size, double tolerance)
        : m_log(log), m_size(size), m_tolerance(tolerance), m_id(++log.created) {}
    QImage image(double time, const std::function<bool()> &interrupted) override {
        ++m_log.decodes;
        const int running = ++m_log.running;
        for (int peak = m_log.peak; running > peak && !m_log.peak.compare_exchange_weak(peak, running);)
            ;
        struct Done {
            std::atomic<int> &running;
            ~Done() {
                --running;
            }
        } done{m_log.running};
        if (m_log.hook)
            m_log.hook(time, interrupted);
        QImage image(m_size, QImage::Format_RGB32);
        image.fill(Qt::darkCyan);
        image.setText("time", QString::number(time, 'f', 6));
        image.setText("decoder", QString::number(m_id));
        image.setText("tolerance", QString::number(m_tolerance, 'f', 6));
        return image;
    }

  private:
    DecoderLog &m_log;
    QSize m_size;
    double m_tolerance;
    int m_id;
};
EditorThumbnailDecoderFactory factory(DecoderLog &log) {
    return [&log](const QString &, QSize size, double tolerance) {
        return std::make_unique<ScriptedDecoder>(log, size, tolerance);
    };
}
double timeOf(const QImage &image) {
    return image.text("time").toDouble();
}
std::optional<QImage> await(QFuture<std::optional<QImage>> future) {
    QDeadlineTimer deadline(10s);
    while (!future.isFinished() && !deadline.hasExpired())
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return future.isFinished() && !future.isCanceled() ? future.result() : std::nullopt;
}
EditorMediaRequest mediaRequest(const QString &path) {
    EditorMediaRequest r;
    r.editorSessionID = "session";
    r.source = EditorMediaInput{path, {}};
    r.source->version.standardizedPath = path;
    MediaManifest manifest;
    manifest.screen.relativePath = "media/screen.mp4";
    r.mediaManifest = manifest;
    return r;
}
EditorPreparedMediaPayload payloadFor(const EditorMediaRequest &r, MediaTimeRange primary) {
    MediaAssetInventory source;
    source.duration = primary.end();
    source.videoTimeRange = primary;
    return {ProjectTimelineMediaPlan(r.sourceSequence.segments, r.mediaManifest, primary),
            {source, {}, {}},
            QSizeF(1280, 720),
            std::nullopt,
            std::nullopt};
}
} // namespace

class ThumbnailTests : public QObject {
    Q_OBJECT
  private slots:
    void permitsServeWaitersInOrderAndDropCancelledOnes() {
        EditorThumbnailPermits permits(2);
        permits.acquire({});
        permits.acquire({});
        QCOMPARE(permits.active(), 2);
        std::atomic_bool cancelFirst = false;
        QStringList served;
        std::mutex servedMutex;
        auto first = QtConcurrent::run([&] {
            try {
                permits.acquire([&] { return cancelFirst.load(); });
                return QString("first");
            } catch (const EditorThumbnailCancelled &) {
                return QString("first cancelled");
            }
        });
        QTest::qWait(30);
        auto second = QtConcurrent::run([&] {
            permits.acquire({});
            std::lock_guard lock(servedMutex);
            served << "second";
        });
        QTest::qWait(30);
        auto third = QtConcurrent::run([&] {
            permits.acquire({});
            std::lock_guard lock(servedMutex);
            served << "third";
        });
        QTest::qWait(30);
        // The cancelled waiter leaves the queue at once and gets no permit.
        cancelFirst = true;
        first.waitForFinished();
        QCOMPARE(first.result(), QString("first cancelled"));
        permits.release();
        second.waitForFinished();
        QTest::qWait(30);
        QCOMPARE(served, QStringList{"second"});
        permits.release();
        third.waitForFinished();
        QCOMPARE(served, (QStringList{"second", "third"}));
        QCOMPARE(permits.active(), 2); // permits passed hand to hand
        permits.release();
        permits.release();
        QCOMPARE(permits.active(), 0);
        cancelFirst = true;
        QVERIFY_THROWS_EXCEPTION(EditorThumbnailCancelled,
                                 permits.acquire([&] { return cancelFirst.load(); }));
    }
    void decoderCachesReusesIdleDecodersAndLimitsActiveWork() {
        DecoderLog log;
        EditorMediaThumbnailDecoder decoder(factory(log), 2);
        const auto a = decoder.image("a.mp4", 1, 1.0, {219.6, 140.2});
        QCOMPARE(a.size(), QSize(220, 140));
        QCOMPARE(timeOf(a), 1.0);
        QCOMPARE(decoder.image("a.mp4", 1, 1.0004, {220, 140}).text("decoder"), a.text("decoder"));
        QCOMPARE(log.decodes.load(), 1); // 1/600 s keys hit the cache
        // A matching idle decoder is leased again instead of reopening media.
        decoder.image("a.mp4", 1, 2.0, {220, 140});
        QCOMPARE(log.created.load(), 1);
        // A different configuration replaces the idle one.
        const auto tolerant = decoder.image("a.mp4", 1, 3.0, {220, 140}, .1);
        QCOMPARE(log.created.load(), 2);
        QCOMPARE(tolerant.text("tolerance").toDouble(), .1);
        QCOMPARE(decoder.idleDecoderCount(), 1);
        // LRU of two pictures: 1.0 was evicted by 2.0 and 3.0.
        QCOMPARE(decoder.cachedImageCount(), 2);
        decoder.image("a.mp4", 1, 1.0, {220, 140});
        QCOMPARE(log.decodes.load(), 4);
        // Two permits: a burst never runs more than two decodes at once.
        QSemaphore gate;
        log.hook = [&](double, const std::function<bool()> &) { gate.acquire(); };
        QList<QFuture<QImage>> burst;
        for (int index = 0; index < 5; ++index)
            burst << QtConcurrent::run([&decoder, index] {
                return decoder.image("a.mp4", 1, 10.0 + index, {220, 140});
            });
        QTRY_COMPARE(log.running.load(), 2);
        QTest::qWait(50);
        QCOMPARE(log.running.load(), 2);
        gate.release(5);
        for (auto &future : burst)
            future.waitForFinished();
        QCOMPARE(log.peak.load(), 2);
        QVERIFY(decoder.idleDecoderCount() <= 2);
    }
    void generationsCancelOlderWorkWithoutRewindingTheCache() {
        DecoderLog log;
        EditorMediaThumbnailDecoder decoder(factory(log));
        QSemaphore started, release;
        std::atomic_bool sawInterruption = false;
        log.hook = [&](double time, const std::function<bool()> &interrupted) {
            if (time != 5.0)
                return;
            started.release();
            while (!interrupted())
                QThread::msleep(2);
            sawInterruption = true;
            throw std::runtime_error("cancelled generator");
        };
        auto old = QtConcurrent::run([&] {
            try {
                decoder.image("a.mp4", 1, 5.0, {220, 140});
                return QString("image");
            } catch (const EditorThumbnailCancelled &) {
                return QString("cancelled");
            } catch (const std::exception &) {
                return QString("failed");
            }
        });
        QVERIFY(started.tryAcquire(1, 5000));
        // A newer source cancels the in-flight lease and clears the cache.
        decoder.image("b.mp4", 2, 1.0, {220, 140});
        old.waitForFinished();
        QCOMPARE(old.result(), QString("cancelled"));
        QVERIFY(sawInterruption.load());
        // A late request for the older source is rejected outright.
        QVERIFY_THROWS_EXCEPTION(EditorThumbnailCancelled,
                                 decoder.image("a.mp4", 1, 1.0, {220, 140}));
        QCOMPARE(decoder.cachedImageCount(), 1);
        const int created = log.created.load();
        decoder.invalidate();
        QCOMPARE(decoder.cachedImageCount(), 0);
        QCOMPARE(decoder.idleDecoderCount(), 0);
        // After invalidation any generation starts over with a fresh decoder.
        decoder.image("a.mp4", 1, 1.0, {220, 140});
        QCOMPARE(log.created.load(), created + 1);
    }
    void timeoutsAndCallerCancellationDiscardTheLease() {
        DecoderLog log;
        EditorMediaThumbnailDecoder decoder(factory(log), 160, 150ms);
        log.hook = [&](double time, const std::function<bool()> &interrupted) {
            if (time != 7.0)
                return;
            while (!interrupted())
                QThread::msleep(2);
            throw std::runtime_error("generator cancelled");
        };
        QElapsedTimer timer;
        timer.start();
        QVERIFY_THROWS_EXCEPTION(EditorThumbnailCancelled,
                                 decoder.image("a.mp4", 1, 7.0, {220, 140}));
        QVERIFY(timer.elapsed() >= 140 && timer.elapsed() < 3000);
        QCOMPARE(decoder.idleDecoderCount(), 0); // a timed-out decoder is not reused
        // The deadline belonged to the expired lease; a slow-but-successful
        // decode afterwards is unaffected by it.
        log.hook = [](double, const std::function<bool()> &) { QThread::msleep(60); };
        QCOMPARE(timeOf(decoder.image("a.mp4", 1, 8.0, {220, 140})), 8.0);
        QCOMPARE(log.created.load(), 2);
        QCOMPARE(timeOf(decoder.image("a.mp4", 1, 9.0, {220, 140})), 9.0);
        QCOMPARE(log.created.load(), 2);
        // A caller cancelled after decoding neither caches nor returns the lease.
        std::atomic_bool cancelled = false;
        log.hook = [&](double, const std::function<bool()> &) { cancelled = true; };
        QVERIFY_THROWS_EXCEPTION(
            EditorThumbnailCancelled,
            decoder.image("a.mp4", 1, 10.0, {220, 140}, 0, [&] { return cancelled.load(); }));
        log.hook = {};
        const int decodes = log.decodes.load();
        decoder.image("a.mp4", 1, 10.0, {220, 140});
        QCOMPARE(log.decodes.load(), decodes + 1);
        QVERIFY_THROWS_EXCEPTION(EditorThumbnailCancelled,
                                 decoder.image("a.mp4", 1, qQNaN(), {220, 140}));
    }
    void sessionThumbnailsFollowTheEditedOutputClock() {
        DecoderLog log;
        EditorMediaSession session(
            [](const EditorMediaRequest &r, const std::function<bool()> &) {
                return payloadFor(r, {0.5, 10});
            },
            factory(log));
        QVERIFY(!await(session.thumbnail(1)));
        auto request = mediaRequest("screen.mp4");
        request.sourceSequence = {QVector<Segment>{{"a", 2, 3, 1}, {"b", 6, 2, 1}}};
        session.prepare(request);
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::ready);
        // Output 1 s is 3 s into the recording's primary range, which starts
        // at 0.5 s on the file clock.
        auto image = await(session.thumbnail(1));
        QVERIFY(image);
        QCOMPARE(timeOf(*image), 3.5);
        QCOMPARE(image->size(), QSize(640, 360));
        QCOMPARE(timeOf(*await(session.thumbnail(4))), 7.5);
        // Clamped: past the end shows the last picture, negative the first.
        QVERIFY(std::abs(timeOf(*await(session.thumbnail(99))) - 8.5) < 1.0 / 600);
        QCOMPARE(timeOf(*await(session.thumbnail(-3))), 2.5);
        QCOMPARE(timeOf(*await(session.thumbnail(qQNaN()))), 2.5);
        // A request that finishes after a newer preparation resolves to nothing.
        QSemaphore gate;
        log.hook = [&](double time, const std::function<bool()> &) {
            if (time > 4 && time < 5)
                gate.acquire();
        };
        auto stale = session.thumbnail(2); // output 2 -> asset 4.5
        auto edited = request;
        edited.sourceSequence = {QVector<Segment>{{"a", 1, 3, 1}}};
        session.prepare(edited);
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::ready);
        gate.release();
        QVERIFY(!await(stale));
        log.hook = {};
        QCOMPARE(timeOf(*await(session.thumbnail(0))), 1.5);
        session.invalidate();
        QVERIFY(!await(session.thumbnail(0)));
    }
    void filmstripPicturesSurviveRepreparationOfTheSameFile() {
        DecoderLog log;
        double primaryStart = 0.5;
        EditorMediaSession session(
            [&](const EditorMediaRequest &r, const std::function<bool()> &) {
                return payloadFor(r, {primaryStart, 10});
            },
            factory(log));
        auto request = mediaRequest("screen.mp4");
        session.prepare(request);
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::ready);
        QVERIFY(!await(session.filmstripThumbnail(-1, 0)));
        auto image = await(session.filmstripThumbnail(2, .02));
        QVERIFY(image);
        QCOMPARE(timeOf(*image), 2.5);
        QCOMPARE(image->size(), QSize(220, 140));
        QCOMPARE(image->text("tolerance").toDouble(), .02);
        QVERIFY(await(session.filmstripThumbnail(6, 0)));
        auto cached = session.filmstripCachedFrames(1, 4);
        QCOMPARE(cached.keys(), QList<qint64>{1200}); // keyed by primary source time
        QCOMPARE(timeOf(cached.value(1200)), 2.5);
        QCOMPARE(session.filmstripCachedFrames(0, 10).size(), 2);
        QVERIFY(session.filmstripCachedFrames(0, 0).isEmpty());
        // A new cut of the same file keeps the pictures; a moved primary range
        // remaps them because the store is keyed by file time.
        request.sourceSequence = {QVector<Segment>{{"a", 1, 3, 1}}};
        primaryStart = 1.5;
        session.prepare(request);
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::ready);
        QCOMPARE(session.filmstripCachedFrames(0, 10).keys().size(), 2);
        QVERIFY(session.filmstripCachedFrames(0, 10).contains(600));
        // Another recording file starts an empty store.
        session.prepare(mediaRequest("other.mp4"));
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::ready);
        QVERIFY(session.filmstripCachedFrames(0, 10).isEmpty());
        QVERIFY(await(session.filmstripThumbnail(1, 0)));
        QCOMPARE(session.filmstripCachedFrames(0, 10).size(), 1);
        session.invalidate();
        QVERIFY(session.filmstripCachedFrames(0, 10).isEmpty());
        // Without a decoder factory, pictures are simply unavailable.
        EditorMediaSession plain([](const EditorMediaRequest &r, const std::function<bool()> &) {
            return payloadFor(r, {0, 10});
        });
        plain.prepare(mediaRequest("screen.mp4"));
        QTRY_COMPARE(plain.lifecycle(), EditorMediaLifecycle::ready);
        QVERIFY(!await(plain.thumbnail(1)));
        QVERIFY(!await(plain.filmstripThumbnail(1, 0)));
    }
    void filmstripTilesSnapToAStableSourceGrid() {
        using namespace TimelineFilmstrip;
        // 1000 x 50 px clip of 10 s at 16:9: tiles are 88.89 px wide.
        const auto tiles = visibleTiles({1000, 50}, 2, 10, 100, 400, {1920, 1080});
        QCOMPARE(tiles.size(), 4);
        QCOMPARE(tiles.first().index, 1);
        QVERIFY(qFuzzyCompare(tiles.first().width, 50 * 16.0 / 9));
        // Centre 133.3 px -> 3.333 s -> 1/15 s grid -> 2000/600.
        QCOMPARE(tiles.first().sample.timeValue, 2000);
        // min(0.12, 10 * 0.0889 / 4, ...) = 0.12 s -> 20 ms buckets -> 72/600.
        QCOMPARE(tiles.first().sample.toleranceValue, qint64(std::floor(.12 * 50)) * 12);
        // Tiles never sample outside the retained clip, and the tolerance
        // shrinks near its ends.
        const auto edge = visibleTiles({1000, 50}, 2.01, .05, 0, 1000, {});
        QCOMPARE(edge.size(), 12); // 16:9 fallback, height-sized tiles
        for (const auto &tile : edge) {
            QVERIFY(tile.sample.timeValue >= qint64(std::ceil(2.01 * 600)));
            QVERIFY(tile.sample.timeValue <= qint64(std::floor(2.06 * 600)) - 1);
            QVERIFY(tile.sample.toleranceValue <= 6);
        }
        QVERIFY(visibleTiles({1000, 50}, 0, 0, 0, 1000, {}).isEmpty());
        QVERIFY(visibleTiles({1000, 50}, 0, 5, 1000, 1200, {}).isEmpty());
        // Short tiles at the tail are cropped, not shortened.
        const auto tail = visibleTiles({100, 50}, 0, 1, 0, 100, {1920, 1080});
        QCOMPARE(tail.size(), 2);
        QVERIFY(qFuzzyCompare(tail.last().width, 100 - 50 * 16.0 / 9));
    }
    void filmstripLoadsPriorityFirstAndRetainsABoundedReservoir() {
        using namespace TimelineFilmstrip;
        QVector<Tile> tiles{{0, 0, 80, {100, 0}},
                            {1, 80, 80, {200, 0}},
                            {2, 160, 80, {200, 0}},
                            {3, 240, 80, {400, 0}}};
        const auto order = loadOrder(tiles, 170, 250);
        QCOMPARE(order.priorityTimes, (QSet<qint64>{200, 400}));
        QVector<qint64> times;
        for (const auto &sample : order.samples)
            times << sample.timeValue;
        QCOMPARE(times, (QVector<qint64>{200, 400, 100}));
        QCOMPARE(nearestTime(300, {100, 200, 400}), std::optional<qint64>(200));
        QCOMPARE(nearestTime(300, {400, 200}), std::optional<qint64>(200)); // tie: earlier
        QCOMPARE(nearestTime(400, {400, 200}), std::optional<qint64>(400));
        QVERIFY(!nearestTime(1, {}));
        QHash<qint64, QImage> frames{{599, {}}, {600, {}}, {1199, {}}, {1200, {}}};
        const auto compatible = compatibleFrames(frames, 1, 1);
        QCOMPARE(compatible.size(), 2);
        QVERIFY(compatible.contains(600) && compatible.contains(1199));
        // Ranking: priority, requested, then nearest to the request centre.
        QList<qint64> decoded{100, 200, 400, 233, 900, 5000};
        const auto retained = retainedTimes(decoded, order);
        QCOMPARE(retained, (QVector<qint64>{200, 400, 100, 233, 900, 5000}));
        QList<qint64> many;
        for (int index = 0; index < 400; ++index)
            many << index * 40;
        QCOMPARE(retainedTimes(many, order).size(), 32);
        LoadOrder wide;
        for (int index = 0; index < 120; ++index)
            wide.samples.push_back({index * 40, 0});
        QCOMPARE(retainedTimes(many, wide).size(), 160);
    }

    void invalidateAndWaitDrainsInFlightDecode() {
        DecoderLog log;
        QSemaphore entered;
        log.hook = [&](double, const std::function<bool()> &interrupted) {
            entered.release();
            while (!interrupted())
                QThread::msleep(5);
        };
        EditorMediaThumbnailDecoder decoder(
            [&](const QString &, QSize size, double tolerance) {
                return std::make_unique<ScriptedDecoder>(log, size, tolerance);
            });
        auto future = QtConcurrent::run([&] {
            try {
                (void)decoder.image(QStringLiteral("clip.mp4"), 1, 0.5, QSizeF(64, 36));
            } catch (const EditorThumbnailCancelled &) {
            }
        });
        QVERIFY(entered.tryAcquire(1, 2000));
        decoder.invalidateAndWait();
        QCOMPARE(log.running.load(), 0);
        future.waitForFinished();
    }
};
QTEST_GUILESS_MAIN(ThumbnailTests)
#include "ThumbnailTests.moc"
