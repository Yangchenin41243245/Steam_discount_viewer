#ifndef PRICECOMPARISONDIALOG_H
#define PRICECOMPARISONDIALOG_H

#include <QDialog>
#include <QHash>
#include "cheapsharkclient.h"

class QLabel;
class QPushButton;
class QTableWidget;

// 此視窗只負責顯示比較結果，網路請求由 CheapSharkClient 處理。
class PriceComparisonDialog : public QDialog
{
    Q_OBJECT
public:
    explicit PriceComparisonDialog(CheapSharkClient *client,
                                   const QString &gameID,
                                   const QString &title,
                                   const QHash<QString, QString> &storeNames,
                                   QWidget *parent = nullptr);

private slots:
    void refresh();
    void showComparison(int requestId, const GameComparison &result);
    void showError(int requestId, const QString &message);
    void openSelectedOffer();

private:
    QString storeName(const QString &storeID) const;
    CheapSharkClient *m_client;
    QString m_gameID;
    QHash<QString, QString> m_storeNames;
    int m_requestId = 0;
    QLabel *m_titleLabel;
    QLabel *m_summary;
    QLabel *m_status;
    QTableWidget *m_table;
    QPushButton *m_refreshBtn;
    QPushButton *m_buyBtn;
};

#endif
