// ============================================================================
// pricehistorydialog.cpp
//
// Qt Charts 的基本結構：
//
//   QChartView（元件，放進 Layout）
//   └─ QChart（一張圖）
//      ├─ QLineSeries × N（線，每條線是一串 (x, y) 點）
//      ├─ QDateTimeAxis（X 軸：時間）
//      └─ QValueAxis（Y 軸：價格）
//
// QDateTimeAxis 的 x 值要用「從 1970/1/1 起算的毫秒數」，
// 所以 append 時寫 t.toMSecsSinceEpoch()。
// ============================================================================

#include "pricehistorydialog.h"

#include <QtWidgets>
#include <QtCharts>   // 一次引入 Qt Charts 的所有類別

// 時間範圍下拉選單：顯示文字 + 往前幾個月（0 = 全部）
static const struct { const char *text; int months; } RANGES[] = {
    { "最近 3 個月", 3 },
    { "最近 1 年",  12 },
    { "最近 3 年",  36 },
    { "全部",        0 },
};

PriceHistoryDialog::PriceHistoryDialog(ItadClient *itad, const QString &steamAppID,
                                       const QString &title, QWidget *parent)
    : QDialog(parent)
    , m_itad(itad)
    , m_steamAppID(steamAppID)
{
    setWindowTitle("價格歷史 - " + title);
    resize(820, 520);

    m_titleLabel = new QLabel(QString("<h3>%1</h3>").arg(title.toHtmlEscaped()));

    m_rangeCombo = new QComboBox;
    for (const auto &r : RANGES)
        m_rangeCombo->addItem(r.text, r.months);
    m_rangeCombo->setCurrentIndex(1);   // 預設「最近 1 年」

    QHBoxLayout *topLayout = new QHBoxLayout;
    topLayout->addWidget(m_titleLabel);
    topLayout->addStretch();
    topLayout->addWidget(new QLabel("時間範圍"));
    topLayout->addWidget(m_rangeCombo);

    m_chartView = new QChartView;
    m_chartView->setRenderHint(QPainter::Antialiasing);   // 反鋸齒，線比較平滑

    m_summaryLabel = new QLabel;
    m_summaryLabel->setTextFormat(Qt::RichText);

    // ITAD 使用條款：應該註明資料來源並附上連結
    QLabel *creditLabel = new QLabel("價格資料來源：<a href='https://isthereanydeal.com/'>IsThereAnyDeal</a>"
                                     "（Steam 美國區）");
    creditLabel->setOpenExternalLinks(true);   // 點連結直接開瀏覽器

    QHBoxLayout *bottomLayout = new QHBoxLayout;
    bottomLayout->addWidget(m_summaryLabel, 1);
    bottomLayout->addWidget(creditLabel);

    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->addLayout(topLayout);
    mainLayout->addWidget(m_chartView, 1);
    mainLayout->addLayout(bottomLayout);

    connect(m_rangeCombo, &QComboBox::currentIndexChanged, this, &PriceHistoryDialog::reload);
    connect(m_itad, &ItadClient::historyReady,  this, &PriceHistoryDialog::onHistoryReady);
    connect(m_itad, &ItadClient::errorOccurred, this, &PriceHistoryDialog::onError);

    reload();
}

void PriceHistoryDialog::reload()
{
    const int months = m_rangeCombo->currentData().toInt();
    m_rangeStart = months > 0 ? QDateTime::currentDateTimeUtc().addMonths(-months) : QDateTime();

    // 不管選哪個範圍都抓全部紀錄：ITAD 只給「價格變動」，如果只抓範圍內的，
    // 就不知道範圍一開始是多少錢（那個價格是更早以前變的）。收到後再由 clipToRange 裁切
    const QDateTime since(QDate(2000, 1, 1), QTime(0, 0), QTimeZone::UTC);

    showMessage("載入中…");
    m_summaryLabel->clear();
    // 記住這次的編號。ItadClient 是共用的，別的視窗的結果也會發到這裡，
    // 而且使用者快速切換範圍時，舊的結果可能比較晚到 —— 編號不同的一律忽略
    m_requestId = m_itad->fetchSteamHistory(m_steamAppID, since, "US");
}

void PriceHistoryDialog::onError(int requestId, const QString &message)
{
    if (requestId != m_requestId)
        return;
    showMessage(message);
}

// 只留下 start 之後的紀錄，並把 start 之前的「最後一筆」移到 start 當起點，
// 因為那個價格一直維持到範圍開始的時候。points 必須由舊到新排好；start 無效 = 不裁切
static QList<PricePoint> clipToRange(const QList<PricePoint> &points, const QDateTime &start)
{
    if (!start.isValid())
        return points;

    QList<PricePoint> result;
    for (const PricePoint &p : points) {
        if (p.time > start) {
            result.append(p);
        } else {
            result = { p };              // 還沒到範圍內：只記住最新的一筆
            result.first().time = start;
        }
    }
    return result;
}

void PriceHistoryDialog::onHistoryReady(int requestId, const QString &title, const QList<PricePoint> &points)
{
    if (requestId != m_requestId)
        return;
    Q_UNUSED(title);
    drawChart(clipToRange(points, m_rangeStart));
}

// 換一張新的 QChart。setChart 不會刪掉舊的圖，要自己 delete
static void replaceChart(QChartView *view, QChart *chart)
{
    QChart *old = view->chart();
    view->setChart(chart);
    delete old;
}

void PriceHistoryDialog::showMessage(const QString &text)
{
    QChart *chart = new QChart;
    chart->setTitle(text);
    chart->legend()->hide();
    replaceChart(m_chartView, chart);
}

// ============================================================================
// 畫圖
//
// ITAD 給的是「價格變動紀錄」，不是每天一筆：
//   11/24 變成 $6.24、12/01 變回 $24.99
// 代表 11/24 ~ 12/01 都是 $6.24。如果直接把點連起來，兩點之間會變成斜線，
// 看起來像價格慢慢漲回去，這是錯的。所以要畫「階梯線」：
//
//   在每個新價格之前，先在同一個時間點放一個「舊價格」的點，
//   線就會先水平走到這個時間，再垂直跳到新價格。
//
//        $24.99 ─────┐           ┌──────
//                    │           │
//        $6.24       └───────────┘
//                  11/24       12/01
//
// deal 是 null（下架）時把線斷開：結束目前這條線，等重新上架再開一條新的。
// ============================================================================
void PriceHistoryDialog::drawChart(const QList<PricePoint> &points)
{
    // 先找出有沒有任何「有在賣」的紀錄
    bool anyAvailable = false;
    for (const PricePoint &p : points)
        anyAvailable = anyAvailable || p.available;
    if (!anyAvailable) {
        showMessage("這段期間沒有 Steam 的價格紀錄\n（Steam 可能沒有販售這款遊戲）");
        return;
    }

    QChart *chart = new QChart;
    QList<QLineSeries *> saleLines, regularLines;   // 每一段（上架期間）各一條
    QLineSeries *sale = nullptr;
    QLineSeries *regular = nullptr;
    double lastPrice = 0, lastRegular = 0;
    double maxPrice = 0;
    QString currency;

    // 統計用
    const PricePoint *lowest = nullptr;
    int saleCount = 0;

    for (const PricePoint &p : points) {
        const qreal x = qreal(p.time.toMSecsSinceEpoch());
        if (p.available) {
            if (!sale) {                        // 開始新的一段
                sale = new QLineSeries;
                regular = new QLineSeries;
                saleLines.append(sale);
                regularLines.append(regular);
            } else {                            // 階梯：先用舊價格走到這個時間點
                sale->append(x, lastPrice);
                regular->append(x, lastRegular);
            }
            sale->append(x, p.price);
            regular->append(x, p.regular);
            lastPrice = p.price;
            lastRegular = p.regular;
            maxPrice = qMax(maxPrice, qMax(p.price, p.regular));
            currency = p.currency;

            if (!lowest || p.price < lowest->price)
                lowest = &p;
            if (p.cut > 0)
                ++saleCount;
        } else if (sale) {                      // 下架：把線畫到這裡就結束
            sale->append(x, lastPrice);
            regular->append(x, lastRegular);
            sale = regular = nullptr;
        }
    }
    // 最後一段還沒結束（目前還在賣）：延伸到現在
    const qreal now = qreal(QDateTime::currentMSecsSinceEpoch());
    if (sale) {
        sale->append(now, lastPrice);
        regular->append(now, lastRegular);
    }

    // ---- 座標軸 ----
    QDateTimeAxis *axisX = new QDateTimeAxis;
    axisX->setFormat("yyyy/MM/dd");
    axisX->setRange(points.first().time, QDateTime::currentDateTime());
    axisX->setTickCount(7);

    QValueAxis *axisY = new QValueAxis;
    axisY->setRange(0, maxPrice * 1.15);   // 上面留一點空間
    axisY->applyNiceNumbers();             // 把刻度調成整齊的數字（$0、$5、$10…），不然會出現 $28.74 這種
    axisY->setLabelFormat("$%.2f");        // printf 格式：$ 加兩位小數（目前以美金為範本）
    axisY->setTitleText("價格 (" + currency + ")");

    chart->addAxis(axisX, Qt::AlignBottom);
    chart->addAxis(axisY, Qt::AlignLeft);

    // ---- 線的樣式，加進圖表 ----
    QPen salePen(QColor(42, 122, 42));     // 售價：綠色實線
    salePen.setWidth(2);
    QPen regularPen(QColor(150, 150, 150)); // 原價：灰色虛線
    regularPen.setStyle(Qt::DashLine);

    auto addLine = [&](QLineSeries *s, const QPen &pen, const QString &name, bool first) {
        s->setPen(pen);
        s->setName(name);
        chart->addSeries(s);                // 要先 addSeries，才能 attachAxis
        s->attachAxis(axisX);
        s->attachAxis(axisY);
        if (!first)                         // 圖例每種線只顯示一次
            chart->legend()->markers(s).first()->setVisible(false);
    };
    for (int i = 0; i < regularLines.size(); ++i)
        addLine(regularLines[i], regularPen, "原價", i == 0);
    for (int i = 0; i < saleLines.size(); ++i) {
        addLine(saleLines[i], salePen, "售價", i == 0);
        // 滑鼠移到線上時，顯示那個位置的日期和價格
        connect(saleLines[i], &QLineSeries::hovered, this, [](const QPointF &pt, bool state) {
            if (state)
                QToolTip::showText(QCursor::pos(),
                    QString("%1\n$%2")
                        .arg(QDateTime::fromMSecsSinceEpoch(qint64(pt.x())).toString("yyyy/MM/dd"))
                        .arg(pt.y(), 0, 'f', 2));
            else
                QToolTip::hideText();
        });
    }

    chart->legend()->setAlignment(Qt::AlignTop);
    replaceChart(m_chartView, chart);

    // ---- 摘要 ----
    QString summary = QString("目前：<b>$%1</b>").arg(lastPrice, 0, 'f', 2);
    if (!sale)
        summary = "目前：<b>Steam 已下架</b>";
    if (lowest)
        summary += QString("　區間最低：<b style='color:#2a7a2a'>$%1</b>（%2，-%3%）")
                       .arg(lowest->price, 0, 'f', 2)
                       .arg(lowest->time.toString("yyyy/MM/dd"))
                       .arg(lowest->cut);
    summary += QString("　特價次數：%1").arg(saleCount);
    m_summaryLabel->setText(summary);
}
