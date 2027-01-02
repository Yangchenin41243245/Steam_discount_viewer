#include "pricecomparisondialog.h"
#include <QtWidgets>
#include <QDesktopServices>
#include <QDateTime>

namespace {
enum Column { Store, Normal, Sale, Discount, Difference, Status, Count };

QString usd(double price)
{
    return QString("US$ %1").arg(price, 0, 'f', 2);
}

// 以實際數字排序，而不是比較 US$ 字串。
class PriceItem : public QTableWidgetItem
{
public:
    PriceItem(const QString &text, double value) : QTableWidgetItem(text)
    {
        setData(Qt::UserRole + 1, value);
        setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    bool operator<(const QTableWidgetItem &other) const override
    {
        return data(Qt::UserRole + 1).toDouble() < other.data(Qt::UserRole + 1).toDouble();
    }
};

QLabel *plainLabel(const QString &text = QString())
{
    QLabel *label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}
}

PriceComparisonDialog::PriceComparisonDialog(CheapSharkClient *client,
                                             const QString &gameID,
                                             const QString &title,
                                             const QHash<QString, QString> &storeNames,
                                             QWidget *parent)
    : QDialog(parent), m_client(client), m_gameID(gameID), m_storeNames(storeNames)
{
    setWindowTitle("各平台比價");
    resize(850, 460);

    m_titleLabel = plainLabel(title);
    QFont titleFont = m_titleLabel->font();
    titleFont.setBold(true);
    titleFont.setPointSize(titleFont.pointSize() + 4);
    m_titleLabel->setFont(titleFont);
    m_summary = plainLabel();
    m_status = plainLabel();

    m_table = new QTableWidget(0, Count);
    m_table->setHorizontalHeaderLabels({"商店 / 平台", "原價", "目前售價", "折扣", "比最低價貴", "狀態"});
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(Store, QHeaderView::Stretch);

    m_refreshBtn = new QPushButton("重新查詢");
    m_buyBtn = new QPushButton("前往選取商店");
    QPushButton *closeBtn = new QPushButton("關閉");

    QHBoxLayout *bottom = new QHBoxLayout;
    bottom->addWidget(m_refreshBtn);
    bottom->addStretch();
    bottom->addWidget(m_buyBtn);
    bottom->addWidget(closeBtn);
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->addWidget(m_titleLabel);
    layout->addWidget(m_summary);
    layout->addWidget(m_table, 1);
    layout->addWidget(m_status);
    layout->addWidget(plainLabel("資料來源：CheapShark（USD）。僅列出目前有報價的 PC 遊戲商店，"
                                "不代表啟動平台；區域限制與台灣實付價格請以商店為準。"));
    layout->addLayout(bottom);

    connect(m_client, &CheapSharkClient::comparisonReady, this, &PriceComparisonDialog::showComparison);
    connect(m_client, &CheapSharkClient::comparisonFailed, this, &PriceComparisonDialog::showError);
    connect(m_refreshBtn, &QPushButton::clicked, this, &PriceComparisonDialog::refresh);
    connect(m_buyBtn, &QPushButton::clicked, this, &PriceComparisonDialog::openSelectedOffer);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() {
        const auto rows = m_table->selectionModel()->selectedRows(Store);
        m_buyBtn->setEnabled(!rows.isEmpty() &&
            !rows.first().data(Qt::UserRole).toString().isEmpty());
    });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, &PriceComparisonDialog::openSelectedOffer);
    refresh();
}

QString PriceComparisonDialog::storeName(const QString &storeID) const
{
    return m_storeNames.value(storeID, storeID == "1" ? QString("Steam") : "商店 #" + storeID);
}

void PriceComparisonDialog::refresh()
{
    m_table->setSortingEnabled(false);
    m_table->setRowCount(0);
    m_summary->clear();
    m_buyBtn->setEnabled(false);
    m_refreshBtn->setEnabled(false);
    m_status->setText("正在查詢所有商店的目前價格…");
    m_requestId = m_client->fetchComparison(m_gameID);
}

void PriceComparisonDialog::showComparison(int requestId, const GameComparison &result)
{
    if (requestId != m_requestId)
        return; // 不接收其他比價視窗或舊請求的結果。
    m_refreshBtn->setEnabled(true);
    if (!result.title.isEmpty())
        m_titleLabel->setText(result.title);
    if (result.offers.isEmpty()) {
        m_status->setText("目前沒有任何商店報價，可稍後重新查詢。");
        return;
    }

    const double lowest = result.offers.first().salePrice;
    QStringList cheapest;
    bool hasSteam = false;
    double steamPrice = 0;
    m_table->setRowCount(result.offers.size());
    for (int row = 0; row < result.offers.size(); ++row) {
        const StoreOffer &offer = result.offers[row];
        const QString name = storeName(offer.storeID);
        const bool best = qRound64(offer.salePrice * 100) == qRound64(lowest * 100);
        if (best)
            cheapest.append(name);
        if (offer.storeID == "1") {
            hasSteam = true;
            steamPrice = offer.salePrice;
        }

        auto *store = new QTableWidgetItem(name);
        store->setData(Qt::UserRole, offer.dealID); // 排序後仍能開啟正確優惠。
        m_table->setItem(row, Store, store);
        m_table->setItem(row, Normal, new PriceItem(usd(offer.normalPrice), offer.normalPrice));
        m_table->setItem(row, Sale, new PriceItem(usd(offer.salePrice), offer.salePrice));
        m_table->setItem(row, Discount, new PriceItem(QString::number(qRound(offer.savings)) + "%", offer.savings));
        const double diff = offer.salePrice - lowest;
        m_table->setItem(row, Difference, new PriceItem(usd(diff), diff));
        m_table->setItem(row, Status, new QTableWidgetItem(best ? "最低價" : ""));
        if (best) {
            for (int col = 0; col < Count; ++col) {
                auto *item = m_table->item(row, col);
                QFont font = item->font();
                font.setBold(true);
                item->setFont(font);
                item->setBackground(QColor("#dff4df"));
                item->setForeground(QColor("#205b2b"));
            }
        }
    }
    QString summary = QString("共 %1 家商店｜目前最低價：%2（%3）")
                          .arg(result.offers.size()).arg(usd(lowest), cheapest.join("、"));
    if (hasSteam)
        summary += QString("\n相較 Steam 最多可省 %1").arg(usd(steamPrice - lowest));
    else
        summary += "\n目前沒有 Steam 報價，無法計算與 Steam 的價差。";
    m_summary->setText(summary);
    m_status->setText("查詢完成：" + QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss"));
    m_table->setSortingEnabled(true);
    m_table->sortByColumn(Sale, Qt::AscendingOrder);
    m_table->selectRow(0);
}

void PriceComparisonDialog::showError(int requestId, const QString &message)
{
    if (requestId != m_requestId)
        return;
    m_status->setText(message);
    m_refreshBtn->setEnabled(true);
    m_buyBtn->setEnabled(false);
}

void PriceComparisonDialog::openSelectedOffer()
{
    const auto rows = m_table->selectionModel()->selectedRows(Store);
    if (rows.isEmpty())
        return;
    const QString dealID = rows.first().data(Qt::UserRole).toString();
    if (!dealID.isEmpty() && !QDesktopServices::openUrl(CheapSharkClient::redirectUrl(dealID)))
        QMessageBox::warning(this, "無法開啟商店", "無法啟動系統瀏覽器。");
}
