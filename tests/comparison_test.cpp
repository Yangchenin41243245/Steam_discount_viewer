// 固定 JSON 測試，不連線也不需要 API Key。
#include "cheapsharkclient.h"
#include <QCoreApplication>
#include <QDebug>

static bool check(bool condition, const char *name)
{
    if (!condition)
        qCritical() << "FAIL:" << name;
    else
        qInfo() << "PASS:" << name;
    return condition;
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    GameComparison result;
    QString error;
    bool ok = true;

    const QByteArray multiple = R"({
        "42": {"info": {"title": "Example Game"}, "deals": [
            {"storeID":"1","dealID":"steam","price":"19.99","retailPrice":"39.99","savings":"50"},
            {"storeID":"2","dealID":"old","price":"15.00","retailPrice":"39.99","savings":"62.49"},
            {"storeID":"2","dealID":"better","price":"9.99","retailPrice":"39.99","savings":"75"},
            {"storeID":"3","dealID":"tie","price":9.99,"retailPrice":39.99,"savings":75},
            {"storeID":"4","dealID":"normal","price":"39.99","retailPrice":"39.99","savings":"0"}
        ]},
        "43": {"info":{"title":"Other Game"},"deals":[
            {"storeID":"1","dealID":"other","price":"0","retailPrice":"1","savings":"100"}
        ]}
    })";
    ok &= check(CheapSharkClient::parseComparison(multiple, "42", result, error), "valid response");
    ok &= check(result.title == "Example Game" && result.offers.size() == 4,
                "exact gameID, deduplicate stores");
    if (result.offers.size() == 4) {
        ok &= check(result.offers[0].dealID == "better" && result.offers[1].dealID == "tie",
                    "ascending prices and tied lowest");
        ok &= check(result.offers[2].storeID == "1" && result.offers[3].savings == 0,
                    "Steam and undiscounted offers kept");
    }

    ok &= check(CheapSharkClient::parseComparison(multiple, "43", result, error)
                && result.offers.size() == 1 && result.offers.first().salePrice == 0,
                "real free offer");
    ok &= check(CheapSharkClient::parseComparison(R"({"42":{"deals":[]}})", "42", result, error)
                && result.offers.isEmpty(), "no offers");
    ok &= check(!CheapSharkClient::parseComparison(multiple, "999", result, error)
                && !error.isEmpty() && result.offers.isEmpty(), "unknown game");
    ok &= check(!CheapSharkClient::parseComparison("{broken", "42", result, error)
                && !error.isEmpty(), "malformed JSON");
    ok &= check(!CheapSharkClient::parseComparison(R"({"42":{"deals":null}})", "42", result, error),
                "missing deals array");
    ok &= check(!CheapSharkClient::parseComparison(R"({"42":{"deals":[
        {"storeID":"2","dealID":"broken","retailPrice":"19.99","savings":"50"}
    ]}})", "42", result, error) && result.offers.isEmpty(), "missing price is not free");
    ok &= check(!CheapSharkClient::parseComparison(R"({"42":{"deals":[
        {"storeID":"2","dealID":"broken","price":"-5","retailPrice":"19.99","savings":"50"}
    ]}})", "42", result, error), "negative price rejected");
    ok &= check(!CheapSharkClient::parseComparison(R"({"42":{"deals":[
        {"storeID":"2","price":"5","retailPrice":"19.99","savings":"50"}
    ]}})", "42", result, error), "missing purchase link rejected");
    return ok ? 0 : 1;
}
