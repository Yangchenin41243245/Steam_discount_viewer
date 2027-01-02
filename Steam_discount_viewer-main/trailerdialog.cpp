// ============================================================================
// trailerdialog.cpp
//
// Qt Multimedia 的基本結構：
//
//   QMediaPlayer（播放器：下載、解碼、控制進度）
//   ├─ setVideoOutput → QVideoWidget（顯示畫面的元件，放進 Layout）
//   └─ setAudioOutput → QAudioOutput（聲音輸出，沒設定就沒有聲音）
//
// 播放器是非同步的：setSource() 和 play() 都馬上回傳，
// 之後的變化（載入中、可以播了、播完了、出錯了）都用訊號通知。
// ============================================================================

#include "trailerdialog.h"

#include <QtWidgets>
#include <QAudioOutput>
#include <QDesktopServices>
#include <QVideoWidget>

// ----------------------------------------------------------------------------
// SeekSlider：點哪裡就跳到哪裡的進度條
// QSlider 預設點在軌道上只會移動「一頁」，不會跳到滑鼠的位置。
// 這裡先把滑桿移到滑鼠位置，再交給 QSlider，它就會當成「抓住滑桿」處理，
// 可以接著拖曳，放開時照常發出 sliderReleased。
// ----------------------------------------------------------------------------
class SeekSlider : public QSlider
{
public:
    SeekSlider() : QSlider(Qt::Horizontal) {}

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            const int handle = style()->pixelMetric(QStyle::PM_SliderLength, nullptr, this);
            setValue(QStyle::sliderValueFromPosition(minimum(), maximum(),
                                                     event->position().toPoint().x() - handle / 2,
                                                     width() - handle));
        }
        QSlider::mousePressEvent(event);
    }
};

// 毫秒 → "1:25"
static QString timeText(qint64 ms)
{
    const qint64 sec = ms / 1000;
    return QString("%1:%2").arg(sec / 60).arg(sec % 60, 2, 10, QChar('0'));
}

// ============================================================================
TrailerDialog::TrailerDialog(SteamClient *steam, const QString &steamAppID,
                             const QString &title, QWidget *parent)
    : QDialog(parent)
    , m_steamAppID(steamAppID)
    , m_player(new QMediaPlayer(this))
    , m_audio(new QAudioOutput(this))
{
    setupUi(title);

    m_player->setVideoOutput(m_video);
    m_player->setAudioOutput(m_audio);

    // ---- 播放器 → 介面 ----
    connect(m_player, &QMediaPlayer::playbackStateChanged, this, &TrailerDialog::updatePlayButton);
    connect(m_player, &QMediaPlayer::mediaStatusChanged,   this, &TrailerDialog::onMediaStatus);
    connect(m_player, &QMediaPlayer::durationChanged, this, [this](qint64 duration) {
        m_seekSlider->setRange(0, int(duration));
        updateTime(m_player->position());
    });
    connect(m_player, &QMediaPlayer::positionChanged, this, [this](qint64 position) {
        if (m_seekSlider->isSliderDown())
            return;   // 使用者正在拖曳，不要把滑桿搶回去
        m_seekSlider->setValue(int(position));
        updateTime(position);
    });
    connect(m_player, &QMediaPlayer::errorOccurred, this,
            [this](QMediaPlayer::Error, const QString &message) {
        setControlsEnabled(false);
        showMessage("無法播放：" + message + "\n可以按右下角的「在 Steam 開啟」觀看");
    });

    // ---- 介面 → 播放器 ----
    connect(m_playBtn, &QPushButton::clicked, this, &TrailerDialog::togglePlay);
    connect(m_fullBtn, &QPushButton::clicked, this, &TrailerDialog::toggleFullScreen);
    // 拖曳時只更新時間文字，放開才真的跳轉：串流每跳一次都要重新下載，不能邊拖邊跳
    connect(m_seekSlider, &QSlider::sliderMoved, this, [this](int value) { updateTime(value); });
    connect(m_seekSlider, &QSlider::sliderReleased, this, [this]() {
        m_player->setPosition(m_seekSlider->value());
    });
    // 人耳對音量的感覺不是線性的，convertVolume 把滑桿的 0~1 換算成實際音量
    auto applyVolume = [this](int value) {
        m_audio->setVolume(QtAudio::convertVolume(value / 100.0f, QtAudio::LogarithmicVolumeScale,
                                                  QtAudio::LinearVolumeScale));
    };
    connect(m_volumeSlider, &QSlider::valueChanged, this, applyVolume);
    applyVolume(m_volumeSlider->value());
    // activated：只有「使用者」選擇時才發出，程式填選單時不會
    connect(m_trailerCombo, &QComboBox::activated, this, &TrailerDialog::playTrailer);

    // ---- 抓預告片清單 ----
    connect(steam, &SteamClient::trailersReady, this, &TrailerDialog::onTrailersReady);
    connect(steam, &SteamClient::errorOccurred, this, &TrailerDialog::onFetchError);
    setControlsEnabled(false);
    showMessage("正在讀取預告片清單…");
    steam->fetchTrailers(m_steamAppID);
}

void TrailerDialog::setupUi(const QString &title)
{
    setWindowTitle("預告片 - " + title);
    resize(860, 560);

    m_trailerCombo = new QComboBox;
    m_trailerCombo->setVisible(false);   // 只有一部時不用選，見 onTrailersReady
    m_trailerCombo->setFocusPolicy(Qt::NoFocus);

    m_messageLabel = new QLabel;
    m_messageLabel->setAlignment(Qt::AlignCenter);
    m_messageLabel->setWordWrap(true);
    m_messageLabel->setTextFormat(Qt::PlainText);
    m_messageLabel->setStyleSheet("background: black; color: white; padding: 16px;");

    m_video = new QVideoWidget;
    m_video->installEventFilter(this);   // 雙擊畫面的事件先送到 eventFilter()

    m_stack = new QStackedWidget;
    m_stack->addWidget(m_messageLabel);
    m_stack->addWidget(m_video);

    m_playBtn = new QPushButton;
    m_seekSlider = new SeekSlider;
    m_timeLabel = new QLabel;
    m_volumeSlider = new QSlider(Qt::Horizontal);
    m_volumeSlider->setRange(0, 100);
    m_volumeSlider->setValue(50);
    m_volumeSlider->setFixedWidth(90);
    m_fullBtn = new QPushButton("全螢幕");
    QPushButton *steamBtn = new QPushButton("在 Steam 開啟");
    connect(steamBtn, &QPushButton::clicked, this, [this]() {
        m_player->pause();   // 避免和瀏覽器的影片同時發出聲音
        QDesktopServices::openUrl(SteamClient::storeUrl(m_steamAppID));
    });

    // 控制元件都不要鍵盤焦點，否則空白鍵、方向鍵會被它們吃掉，到不了 keyPressEvent
    const QList<QWidget *> controls { m_playBtn, m_seekSlider, m_volumeSlider, m_fullBtn, steamBtn };
    for (QWidget *w : controls)
        w->setFocusPolicy(Qt::NoFocus);
    // QDialog 裡的按鈕預設按 Enter 就會觸發，這裡不需要
    for (QPushButton *b : { m_playBtn, m_fullBtn, steamBtn })
        b->setAutoDefault(false);

    QHBoxLayout *barLayout = new QHBoxLayout;
    barLayout->addWidget(m_playBtn);
    barLayout->addWidget(m_seekSlider, 1);
    barLayout->addWidget(m_timeLabel);
    barLayout->addWidget(new QLabel("音量"));
    barLayout->addWidget(m_volumeSlider);
    barLayout->addWidget(m_fullBtn);
    barLayout->addWidget(steamBtn);

    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->addWidget(m_trailerCombo);
    mainLayout->addWidget(m_stack, 1);
    mainLayout->addLayout(barLayout);

    updatePlayButton();
    updateTime(0);
}

// ============================================================================
// 預告片清單
// ============================================================================
void TrailerDialog::onTrailersReady(const QString &steamAppID, const QList<Trailer> &trailers)
{
    // SteamClient 是共用的，別款遊戲的結果也會發到這裡；已經有清單了也不要重播
    if (steamAppID != m_steamAppID || !m_trailers.isEmpty())
        return;
    if (trailers.isEmpty()) {
        showMessage("這款遊戲在 Steam 上沒有預告片");
        return;
    }

    m_trailers = trailers;
    for (const Trailer &t : trailers)
        m_trailerCombo->addItem(t.name);
    m_trailerCombo->setVisible(trailers.size() > 1);
    playTrailer(0);
}

void TrailerDialog::onFetchError(const QString &steamAppID, const QString &message)
{
    if (steamAppID == m_steamAppID && m_trailers.isEmpty())
        showMessage(message);
}

void TrailerDialog::playTrailer(int index)
{
    if (index < 0 || index >= m_trailers.size())
        return;
    setControlsEnabled(false);
    showMessage("影片載入中…");
    m_player->setSource(m_trailers[index].hlsUrl);
    m_player->play();   // 還沒載入完也可以先呼叫，載入好就會自動開始
}

// ============================================================================
// 播放控制
// ============================================================================
void TrailerDialog::onMediaStatus(QMediaPlayer::MediaStatus status)
{
    // 可以播了：從文字頁切到影片頁
    if (status == QMediaPlayer::LoadedMedia || status == QMediaPlayer::BufferedMedia) {
        m_stack->setCurrentWidget(m_video);
        setControlsEnabled(true);
    }
}

void TrailerDialog::togglePlay()
{
    if (!m_playBtn->isEnabled())
        return;   // 還沒載入好（按空白鍵也會走到這裡）
    if (m_player->playbackState() == QMediaPlayer::PlayingState)
        m_player->pause();
    else
        m_player->play();   // 播完之後再按，會從頭開始
}

void TrailerDialog::updatePlayButton()
{
    m_playBtn->setText(m_player->playbackState() == QMediaPlayer::PlayingState ? "暫停" : "播放");
}

void TrailerDialog::updateTime(qint64 position)
{
    m_timeLabel->setText(timeText(position) + " / " + timeText(m_player->duration()));
}

void TrailerDialog::showMessage(const QString &text)
{
    m_messageLabel->setText(text);
    m_stack->setCurrentWidget(m_messageLabel);
}

void TrailerDialog::setControlsEnabled(bool on)
{
    m_playBtn->setEnabled(on);
    m_seekSlider->setEnabled(on);
}

// ============================================================================
// 全螢幕與鍵盤
// 讓整個視窗全螢幕（而不是只有影片），這樣控制列還在，進度和音量都能繼續調整
// ============================================================================
void TrailerDialog::toggleFullScreen()
{
    // 用 ^（XOR）只切換「全螢幕」這一個狀態，離開時會恢復原本的大小或最大化
    setWindowState(windowState() ^ Qt::WindowFullScreen);
    m_fullBtn->setText(isFullScreen() ? "離開全螢幕" : "全螢幕");
}

void TrailerDialog::reject()
{
    if (isFullScreen())
        toggleFullScreen();
    else
        QDialog::reject();
}

void TrailerDialog::keyPressEvent(QKeyEvent *event)
{
    switch (event->key()) {
    case Qt::Key_Space:
        togglePlay();
        break;
    case Qt::Key_F:
        toggleFullScreen();
        break;
    case Qt::Key_Left:
    case Qt::Key_Right:
        if (m_seekSlider->isEnabled()) {
            const qint64 step = event->key() == Qt::Key_Left ? -5000 : 5000;
            m_player->setPosition(qBound<qint64>(0, m_player->position() + step, m_player->duration()));
        }
        break;
    default:
        QDialog::keyPressEvent(event);   // Esc 由 QDialog 處理 → reject()
    }
}

bool TrailerDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_video && event->type() == QEvent::MouseButtonDblClick) {
        toggleFullScreen();
        return true;   // 處理完了，不用再往下傳
    }
    return QDialog::eventFilter(watched, event);
}
