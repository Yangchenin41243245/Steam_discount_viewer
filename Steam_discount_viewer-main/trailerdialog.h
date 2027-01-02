// ============================================================================
// trailerdialog.h —— 預告片播放器視窗
//
// 主視窗按「觀看預告片」時開啟，和價格歷史一樣是「非強制回應」視窗。
//
// 流程：
//   建構函式 → SteamClient::fetchTrailers()
//   → （等網路）→ onTrailersReady() 填下拉選單 → playTrailer(0) → QMediaPlayer 開始串流
//
// 快捷鍵：空白鍵 播放/暫停、←→ 倒退/快轉 5 秒、F 或雙擊畫面 全螢幕、Esc 離開全螢幕/關閉
// ============================================================================

#ifndef TRAILERDIALOG_H
#define TRAILERDIALOG_H

#include <QDialog>
#include <QList>
#include <QMediaPlayer>
#include "steamclient.h"   // 要用到 Trailer

class QAudioOutput;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QStackedWidget;
class QVideoWidget;

class TrailerDialog : public QDialog
{
    Q_OBJECT

public:
    // steam 是主視窗共用的那一個 SteamClient（不屬於這個視窗，不會被這裡刪掉）
    TrailerDialog(SteamClient *steam, const QString &steamAppID, const QString &title,
                  QWidget *parent = nullptr);

public slots:
    void reject() override;   // Esc：全螢幕時先離開全螢幕，否則關閉視窗

protected:
    void keyPressEvent(QKeyEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;   // 接收影片畫面的雙擊

private slots:
    void onTrailersReady(const QString &steamAppID, const QList<Trailer> &trailers);
    void onFetchError(const QString &steamAppID, const QString &message);
    void playTrailer(int index);
    void togglePlay();
    void toggleFullScreen();
    void onMediaStatus(QMediaPlayer::MediaStatus status);
    void updatePlayButton();

private:
    void setupUi(const QString &title);
    void showMessage(const QString &text);   // 影片區改顯示文字（載入中 / 錯誤 / 沒有預告片）
    void setControlsEnabled(bool on);
    void updateTime(qint64 position);        // 「0:12 / 1:25」

    QString        m_steamAppID;
    QList<Trailer> m_trailers;

    QMediaPlayer *m_player;         // 負責下載串流、解碼
    QAudioOutput *m_audio;          // 聲音輸出（音量在這裡調）

    QComboBox      *m_trailerCombo; // 有多部預告片時切換
    QStackedWidget *m_stack;        // 第 0 頁：文字；第 1 頁：影片
    QLabel         *m_messageLabel;
    QVideoWidget   *m_video;
    QPushButton    *m_playBtn;
    QSlider        *m_seekSlider;
    QLabel         *m_timeLabel;
    QSlider        *m_volumeSlider;
    QPushButton    *m_fullBtn;
};

#endif // TRAILERDIALOG_H
