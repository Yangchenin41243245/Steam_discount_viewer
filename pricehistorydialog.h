// ============================================================================
// pricehistorydialog.h —— 價格歷史圖表視窗
//
// 主視窗按「價格歷史」時開啟。是「非強制回應 (modeless)」視窗：
// 用 show() 而不是 exec() 開，開著的時候主視窗照常可以操作，也可以同時開好幾個。
//
// 流程：
//   建構函式 → reload() → ItadClient::fetchSteamHistory()
//   → （等網路）→ onHistoryReady() → drawChart() 用 Qt Charts 畫出階梯線
// ============================================================================

#ifndef PRICEHISTORYDIALOG_H
#define PRICEHISTORYDIALOG_H

#include <QDateTime>
#include <QDialog>
#include <QList>
#include "itadclient.h"   // 要用到 PricePoint

class QChartView;
class QComboBox;
class QLabel;

class PriceHistoryDialog : public QDialog
{
    Q_OBJECT

public:
    // itad 是主視窗共用的那一個 ItadClient（不屬於這個視窗，不會被這裡刪掉）
    PriceHistoryDialog(ItadClient *itad, const QString &steamAppID, const QString &title,
                       QWidget *parent = nullptr);

private slots:
    void reload();   // 依目前選的時間範圍重新抓資料
    void onHistoryReady(int requestId, const QString &title, const QList<PricePoint> &points);
    void onError(int requestId, const QString &message);

private:
    void drawChart(const QList<PricePoint> &points);
    void showMessage(const QString &text);   // 圖表區只顯示一行文字（載入中 / 錯誤 / 沒資料）

    ItadClient *m_itad;
    QString     m_steamAppID;
    int         m_requestId = 0;   // 最後一次送出的請求編號，舊的回應直接丟掉
    QDateTime   m_rangeStart;      // 時間範圍的起點；無效 = 全部

    QLabel     *m_titleLabel;
    QComboBox  *m_rangeCombo;      // 時間範圍
    QChartView *m_chartView;
    QLabel     *m_summaryLabel;    // 圖表下方的摘要（目前價格、區間最低…）
};

#endif // PRICEHISTORYDIALOG_H
