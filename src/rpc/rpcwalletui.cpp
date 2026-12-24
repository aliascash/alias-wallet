// SPDX-FileCopyrightText: © 2026 ALIAS Developers
// SPDX-FileCopyrightText: © 2020 Alias Developers
// SPDX-FileCopyrightText: © 2016 SpectreCoin Developers
// SPDX-FileCopyrightText: © 2011 Bitcoin Developers
//
// SPDX-License-Identifier: MIT

// Transaction list and detail view of the 4.4.1 Qt wallet, served over JSON-RPC.
// Ported from qt/transactionrecord.cpp, qt/transactiondesc.cpp, qt/transactiontablemodel.cpp
// and qt/bitcoinunits.cpp. Translations are the English (alias_en) strings.

#include "init/init.h"
#include "main.h"
#include "rpc/rpcserver.h"
#include "wallet/wallet.h"
#include "wallet/txdb.h"
#include "wallet/walletdb.h"
#include "key/extkey.h"
#include "kernel/chainparams.h"
#include "anon/ringsig.h"
#include "base58.h"

#include <openssl/rand.h>

#include <algorithm>
#include <ctime>
#include <limits>

using namespace json_spirit;

namespace {

class TransactionStatus
{
public:
    enum Status {
        Confirmed,
        OpenUntilDate,
        OpenUntilBlock,
        Offline,
        Unconfirmed,
        Confirming,
        Conflicted,
        Immature,
        MaturesWarning,
        NotAccepted
    };

    bool countsForBalance = false;
    std::string sortKey;
    int matures_in = 0;
    Status status = Offline;
    int64_t depth = 0;
    int64_t open_for = 0;
};

class TransactionRecord
{
public:
    enum Type
    {
        Other,
        Generated,
        GeneratedSPECTRE,
        GeneratedDonation,
        GeneratedSPECTREDonation,
        GeneratedContribution,
        GeneratedSPECTREContribution,
        SendToAddress,
        SendToOther,
        RecvWithAddress,
        RecvFromOther,
        SendToSelf,
        SendToSelfSPECTRE,
        RecvSpectre,
        SendSpectre,
        ConvertXSPECtoSPECTRE,
        ConvertSPECTREtoXSPEC
    };

    static const int RecommendedNumConfirmations = 6;

    TransactionRecord(uint256 hash, int64_t time):
            hash(hash), time(time), type(Other), debit(0), credit(0), currency(PUBLIC), idx(0) {}

    TransactionRecord(uint256 hash, int64_t time, Type type, const std::string &address, const std::string &narration,
                      int64_t debit, int64_t credit, const Currency &currency, int idx = 0):
            hash(hash), time(time), type(type), address(address), narration(narration), debit(debit), credit(credit),
            currency(currency), idx(idx) {}

    uint256 hash;
    int64_t time;
    Type type;
    std::string address;
    std::string narration;
    int64_t debit;
    int64_t credit;
    Currency currency;
    int idx;
    TransactionStatus status;

    std::string getTxID() const { return hash.ToString() + strprintf("-%03d", idx); }
    void updateStatus(const CWalletTx &wtx);
};

bool showTransaction(const CWalletTx &wtx)
{
    // Ensures we show generated coins / mined transactions at depth 1
    return !(wtx.IsCoinBase() && !wtx.IsInMainChain());
}

std::string getTypeLabel(int type)
{
    switch (type)
    {
    case TransactionRecord::RecvWithAddress:              return "Public received with";
    case TransactionRecord::RecvFromOther:                return "Public received from";
    case TransactionRecord::SendToAddress:
    case TransactionRecord::SendToOther:                  return "Public sent to";
    case TransactionRecord::SendToSelf:                   return "Public sent to self";
    case TransactionRecord::SendToSelfSPECTRE:            return "Private sent to self";
    case TransactionRecord::Generated:                    return "Public staked";
    case TransactionRecord::GeneratedDonation:            return "Public donated";
    case TransactionRecord::GeneratedContribution:        return "Public contributed";
    case TransactionRecord::GeneratedSPECTRE:             return "Private staked";
    case TransactionRecord::GeneratedSPECTREDonation:     return "Private donated";
    case TransactionRecord::GeneratedSPECTREContribution: return "Private contributed";
    case TransactionRecord::RecvSpectre:                  return "Private received with";
    case TransactionRecord::SendSpectre:                  return "Private sent to";
    case TransactionRecord::ConvertSPECTREtoXSPEC:        return "Private to Public";
    case TransactionRecord::ConvertXSPECtoSPECTRE:        return "Public to Private";
    case TransactionRecord::Other:                        return "Other";
    default:                                              return "";
    }
}

std::string getTypeShort(int type)
{
    switch (type)
    {
    case TransactionRecord::Generated:
    case TransactionRecord::GeneratedSPECTRE:
        return "staked";
    case TransactionRecord::GeneratedDonation:
    case TransactionRecord::GeneratedSPECTREDonation:
        return "donated";
    case TransactionRecord::GeneratedContribution:
    case TransactionRecord::GeneratedSPECTREContribution:
        return "contributed";
    case TransactionRecord::RecvWithAddress:
    case TransactionRecord::RecvFromOther:
    case TransactionRecord::RecvSpectre:
        return "input";
    case TransactionRecord::SendToAddress:
    case TransactionRecord::SendToOther:
    case TransactionRecord::SendSpectre:
        return "output";
    case TransactionRecord::SendToSelf:
    case TransactionRecord::SendToSelfSPECTRE:
    case TransactionRecord::ConvertXSPECtoSPECTRE:
    case TransactionRecord::ConvertSPECTREtoXSPEC:
        return "inout";
    default:
        return "other";
    }
}

std::string stealthEncoded(const CTxDestination &dest)
{
    return dest.type() == typeid(CStealthAddress) ? boost::get<CStealthAddress>(dest).Encoded() : "";
}

std::vector<TransactionRecord> decomposeTransaction(const CWallet *wallet, const CWalletTx &wtx)
{
    std::vector<TransactionRecord> parts;
    int64_t nTime = wtx.GetTxTime();

    int64_t nCredit = wtx.GetCredit();
    int64_t nDebit = wtx.GetDebit();
    int64_t nNet = nCredit - nDebit;
    uint256 hash = wtx.GetHash();
    std::map<std::string, std::string> mapValue = wtx.mapValue;

    char cbuf[256];

    if (wtx.nVersion == ANON_TXN_VERSION)
    {
        int64_t allFee;
        std::string strSentAccount;
        std::list<CTxDestinationDetail> listReceived;
        std::list<CTxDestinationDetail> listSent;

        wtx.GetDestinationDetails(listReceived, listSent, allFee, strSentAccount);

        if (wtx.IsAnonCoinStake() && !listReceived.empty())
        {
            const auto & destinationR = listReceived.front();
            int64_t stakingReward = allFee < 0 ? -allFee : destinationR.amount;
            TransactionRecord sub(hash, nTime, TransactionRecord::GeneratedSPECTRE, stealthEncoded(destinationR.address),
                                  destinationR.narration, 0, stakingReward, destinationR.currency, parts.size());

            for (const auto & destination: listSent)
            {
                std::string strAddress = CBitcoinAddress(destination.address).ToString();
                if (strAddress == Params().GetDevContributionAddress() || strAddress == Params().GetSupplyIncreaseAddress())
                {
                    sub.address = strAddress;
                    int blockHeight = wtx.GetDepthAndHeightInMainChain().second;
                    if (blockHeight < 0 || blockHeight % 6 == 0)
                        sub.type = TransactionRecord::GeneratedSPECTREContribution;
                    else
                        sub.type = TransactionRecord::GeneratedSPECTREDonation;
                    break;
                }
            }
            parts.push_back(sub);
        }
        else if (listReceived.size() > 0 && listSent.size() > 0)
        {
            // Transfer within account
            TransactionRecord::Type trxType = TransactionRecord::SendToSelfSPECTRE;
            const auto & destinationS = listSent.front();
            const auto & destinationR = listReceived.front();

            if (destinationS.currency == PUBLIC && destinationR.currency == PRIVATE)
                trxType = TransactionRecord::ConvertXSPECtoSPECTRE;
            else if (destinationS.currency == PRIVATE && destinationR.currency == PUBLIC)
                trxType = TransactionRecord::ConvertSPECTREtoXSPEC;

            for (const auto & destination : listReceived)
                parts.push_back(TransactionRecord(hash, nTime, trxType, stealthEncoded(destination.address),
                        destination.narration, 0, destination.amount, destination.currency, parts.size()));
        }
        else
        {
            for (const auto & destination: listSent)
                parts.push_back(TransactionRecord(hash, nTime, TransactionRecord::SendSpectre, stealthEncoded(destination.address),
                        destination.narration, parts.size() == 0 ? -(destination.amount + allFee): -destination.amount, // add trx fees to first trx record
                        0, destination.currency, parts.size()));

            for (const auto & destination : listReceived)
                parts.push_back(TransactionRecord(hash, nTime, TransactionRecord::RecvSpectre, stealthEncoded(destination.address),
                        destination.narration, 0, destination.amount, destination.currency, parts.size()));
        }

        return parts;
    }

    if (nNet > 0 || wtx.IsCoinBase() || wtx.IsCoinStake())
    {
        // Credit
        for (unsigned int nOut = 0; nOut < wtx.vout.size(); nOut++)
        {
            const CTxOut& txout = wtx.vout[nOut];

            if (wallet->IsMine(txout))
            {
                TransactionRecord sub(hash, nTime);
                sub.idx = parts.size(); // sequence number

                CTxDestination address;

                sub.credit = txout.nValue;
                if (ExtractDestination(txout.scriptPubKey, address) && IsDestMine(*wallet, address))
                {
                    sub.type = TransactionRecord::RecvWithAddress;
                    sub.address = CBitcoinAddress(address).ToString();
                } else
                {
                    // Received by IP connection (deprecated features), or a multisignature or other non-simple transaction
                    sub.type = TransactionRecord::RecvFromOther;
                    sub.address = mapValue["from"];
                }

                snprintf(cbuf, sizeof(cbuf), "n_%u", nOut);
                mapValue_t::const_iterator mi = wtx.mapValue.find(cbuf);
                if (mi != wtx.mapValue.end() && !mi->second.empty())
                    sub.narration = mi->second;

                if (wtx.IsCoinBase())
                    sub.type = TransactionRecord::Generated;

                if (wtx.IsCoinStake())
                {
                    sub.type = TransactionRecord::Generated;
                    if (nDebit > 0) // handle foreign stakes
                    {
                        sub.credit = nNet > 0 ? nNet : fabs(wtx.GetValueOut() - nDebit);

                        // check if stake was contributed
                        for (const auto & txout : wtx.vout)
                        {
                            CTxDestination address;
                            if (ExtractDestination(txout.scriptPubKey, address))
                            {
                                std::string strAddress = CBitcoinAddress(address).ToString();
                                if (strAddress == Params().GetDevContributionAddress() || strAddress == Params().GetSupplyIncreaseAddress())
                                {
                                    sub.address = strAddress;
                                    int blockHeight = wtx.GetDepthAndHeightInMainChain().second;
                                    if (blockHeight < 0 || blockHeight % 6 == 0)
                                        sub.type = TransactionRecord::GeneratedContribution;
                                    else
                                        sub.type = TransactionRecord::GeneratedDonation;
                                    break;
                                }
                            }
                        }
                    }
                    parts.push_back(sub);
                    break;
                }
                parts.push_back(sub);
            }
        }
    } else
    {
        bool fAllFromMe = true;
        for (const CTxIn& txin : wtx.vin)
        {
            if (wallet->IsMine(txin))
                continue;
            fAllFromMe = false;
            break;
        }

        bool fAllToMe = true;
        for (const CTxOut& txout : wtx.vout)
        {
            opcodetype firstOpCode;
            CScript::const_iterator pc = txout.scriptPubKey.begin();
            if (txout.scriptPubKey.GetOp(pc, firstOpCode) && firstOpCode == OP_RETURN)
                continue;
            if (wallet->IsMine(txout))
                continue;

            fAllToMe = false;
            break;
        }

        if (fAllFromMe && fAllToMe)
        {
            // Payment to self
            int64_t nChange = wtx.GetChange();

            std::string narration("");
            for (mapValue_t::const_iterator mi = wtx.mapValue.begin(); mi != wtx.mapValue.end(); ++mi)
            {
                if (mi->first.compare(0, 2, "n_") != 0)
                    continue;
                narration = mi->second;
                break;
            }

            parts.push_back(TransactionRecord(hash, nTime, TransactionRecord::SendToSelf, "", narration,
                            -(nDebit - nChange), nCredit - nChange, PUBLIC));
        } else
        if (fAllFromMe)
        {
            // Debit
            int64_t nTxFee = nDebit - wtx.GetValueOut();

            for (unsigned int nOut = 0; nOut < wtx.vout.size(); nOut++)
            {
                const CTxOut& txout = wtx.vout[nOut];

                TransactionRecord sub(hash, nTime);
                sub.idx = parts.size();

                opcodetype firstOpCode;
                CScript::const_iterator pc = txout.scriptPubKey.begin();
                if (txout.scriptPubKey.GetOp(pc, firstOpCode) && firstOpCode == OP_RETURN)
                    continue;

                // Ignore parts sent to self, as this is usually the change
                if (wallet->IsMine(txout))
                    continue;

                CTxDestination address;
                if (ExtractDestination(txout.scriptPubKey, address))
                {
                    sub.type = TransactionRecord::SendToAddress;
                    sub.address = CBitcoinAddress(address).ToString();
                } else
                {
                    // Sent to IP, or other non-address transaction like OP_EVAL
                    sub.type = TransactionRecord::SendToOther;
                    sub.address = mapValue["to"];
                }

                snprintf(cbuf, sizeof(cbuf), "n_%u", nOut);
                mapValue_t::const_iterator mi = wtx.mapValue.find(cbuf);
                if (mi != wtx.mapValue.end() && !mi->second.empty())
                    sub.narration = mi->second;

                int64_t nValue = txout.nValue;
                // Add fee to first output
                if (nTxFee > 0)
                {
                    nValue += nTxFee;
                    nTxFee = 0;
                }
                sub.debit = -nValue;

                parts.push_back(sub);
            }
        } else
        {
            // Mixed debit transaction, can't break down payees
            parts.push_back(TransactionRecord(hash, nTime, TransactionRecord::Other, "", "", nNet, 0, PUBLIC));
        }
    }

    return parts;
}

void TransactionRecord::updateStatus(const CWalletTx &wtx)
{
    AssertLockHeld(cs_main);

    int nHeight = std::numeric_limits<int>::max();

    // Find the block the tx is in
    if (nNodeMode == NT_FULL)
    {
        std::map<uint256, CBlockIndex*>::iterator mi = mapBlockIndex.find(wtx.hashBlock);
        if (mi != mapBlockIndex.end())
            nHeight = mi->second->nHeight;
    } else
    {
        std::map<uint256, CBlockThinIndex*>::iterator mi = mapBlockThinIndex.find(wtx.hashBlock);
        if (mi != mapBlockThinIndex.end())
            nHeight = mi->second->nHeight;
    }

    // Same key the 4.4.1 table sorted on (descending)
    status.sortKey = strprintf("%010d-%01d-%010u-%03d",
                               wtx.nTime,
                               nHeight,
                               (wtx.IsCoinBase() ? 1 : 0),
                               idx);

    status.countsForBalance = wtx.IsTrusted() && !(wtx.GetBlocksToMaturity() > 0);
    status.depth = wtx.GetDepthInMainChain();

    if (!wtx.IsFinal())
    {
        if (wtx.nLockTime < LOCKTIME_THRESHOLD)
        {
            status.status = TransactionStatus::OpenUntilBlock;
            status.open_for = nBestHeight - wtx.nLockTime;
        } else
        {
            status.status = TransactionStatus::OpenUntilDate;
            status.open_for = wtx.nLockTime;
        }
    } else
    if (type == Generated || type == GeneratedSPECTRE ||
        type == GeneratedDonation || type == GeneratedSPECTREDonation ||
        type == GeneratedContribution || type == GeneratedSPECTREContribution)
    {
        // For generated transactions, determine maturity
        if (wtx.GetBlocksToMaturity() > 0)
        {
            status.status = TransactionStatus::Immature;

            if (wtx.IsInMainChain())
            {
                status.matures_in = wtx.GetBlocksToMaturity();

                // Check if the block was requested by anyone
                if (GetAdjustedTime() - wtx.nTimeReceived > 2 * 60 && wtx.GetRequestCount() == 0)
                    status.status = TransactionStatus::MaturesWarning;
            } else
                status.status = TransactionStatus::NotAccepted;
        } else
            status.status = TransactionStatus::Confirmed;
    } else
    {
        if (status.depth < 0)
            status.status = TransactionStatus::Conflicted;
        else if (GetAdjustedTime() - wtx.nTimeReceived > 2 * 60 && wtx.GetRequestCount() == 0)
            status.status = TransactionStatus::Offline;
        else if (status.depth == 0)
            status.status = TransactionStatus::Unconfirmed;
        else if (status.depth < (currency == PRIVATE ? MIN_ANON_SPEND_DEPTH : RecommendedNumConfirmations))
            status.status = TransactionStatus::Confirming;
        else
            status.status = TransactionStatus::Confirmed;
    }
}

// English numerus form of tr("... %n ...(s)")
std::string plural(int64_t n, const std::string &one, const std::string &many)
{
    return strprintf("%d", n) + (n == 1 ? one : many);
}

// GUIUtil::dateTimeStr: QLocale ShortFormat, rendered as en_US in local time
std::string dateTimeStr(int64_t nTime)
{
    time_t t = (int32_t)nTime;
    struct tm tm;
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    int hour12 = tm.tm_hour % 12 == 0 ? 12 : tm.tm_hour % 12;
    return strprintf("%d/%d/%02d %d:%02d %s", tm.tm_mon + 1, tm.tm_mday, tm.tm_year % 100,
                     hour12, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
}

// GUIUtil::HtmlEscape (QString::toHtmlEscaped)
std::string HtmlEscape(const std::string &str, bool fMultiLine = false)
{
    std::string escaped;
    escaped.reserve(str.size());
    for (char c : str)
    {
        switch (c)
        {
        case '<': escaped += "&lt;"; break;
        case '>': escaped += "&gt;"; break;
        case '&': escaped += "&amp;"; break;
        case '"': escaped += "&quot;"; break;
        case '\n': escaped += fMultiLine ? "<br>\n" : "\n"; break;
        default: escaped += c;
        }
    }
    return escaped;
}

// BitcoinUnits::format for unit ALIAS (8 decimals, trailing zeros trimmed to at least 2)
std::string formatAmount(int64_t n, bool fPlus = false)
{
    int64_t n_abs = (n > 0 ? n : -n);
    std::string quotient_str = strprintf("%d", n_abs / COIN);
    std::string remainder_str = strprintf("%08d", n_abs % COIN);

    size_t nKeep = remainder_str.size();
    while (nKeep > 2 && remainder_str[nKeep - 1] == '0')
        --nKeep;
    remainder_str.resize(nKeep);

    if (n < 0)
        quotient_str.insert(0, "-");
    else if (fPlus && n > 0)
        quotient_str.insert(0, "+");
    return quotient_str + "." + remainder_str;
}

std::string formatWithUnit(int64_t amount, bool plussign = false)
{
    return formatAmount(amount, plussign) + " ALIAS";
}

std::string formatWithUnitCurrency(int64_t amount, Currency currency, bool plussign = false)
{
    return formatWithUnit(amount, plussign) + " " + (currency == PUBLIC ? "(public)" : "(private)");
}

// AddressTableModel rows (address -> label), as refreshAddressTable() builds them
std::map<std::string, std::string> addressTable(const CWallet *wallet)
{
    std::map<std::string, std::string> table;
    for (const auto &item : wallet->mapAddressBook)
    {
        if (IsStealthAddressMappingLabel(item.second))
            continue;
        table.emplace(CBitcoinAddress(item.first).ToString(), item.second);
    }
    for (const auto &sx : wallet->stealthAddresses)
        table.emplace(sx.Encoded(), sx.label);
    for (const auto &ea : wallet->mapExtAccounts)
        for (const auto &aks : ea.second->mapStealthKeys)
            table.emplace(aks.second.ToStealthAddress(), aks.second.sLabel);
    return table;
}

class RecordFormatter
{
public:
    explicit RecordFormatter(CWallet *wallet) : wallet(wallet), table(addressTable(wallet)) {}

    // AddressTableModel::labelForAddress (a table row with an empty label reads "(no label)")
    std::string labelForAddress(const std::string &address) const
    {
        if (address.empty())
            return "";

        auto it = table.find(address);
        if (it != table.end())
            return it->second.empty() ? "(no label)" : it->second;

        CStealthAddress stealthAddress;
        if (wallet->GetStealthAddress(address, stealthAddress))
        {
            if (!stealthAddress.label.empty())
                return stealthAddress.label;
        }
        else
        {
            CBitcoinAddress address_parsed(address);
            auto mi = wallet->mapAddressBook.find(address_parsed.Get());
            if (mi != wallet->mapAddressBook.end())
            {
                if (wallet->GetStealthAddress(mi->second, stealthAddress))
                    return !stealthAddress.label.empty() ? stealthAddress.label : stealthAddress.Encoded();
                return mi->second;
            }
        }
        return "";
    }

    // TransactionTableModel::lookupAddress (display-addresses option off, its default)
    std::string lookupAddress(const std::string &address, bool tooltip) const
    {
        if (address.empty())
            return "unknown";

        std::string label = labelForAddress(address);
        bool hasLabel = !label.empty();
        std::string description;

        if (hasLabel)
            description += label + " ";

        if (!hasLabel || tooltip)
        {
            if (hasLabel)
                description += "(";
            if (address.length() == 102)
                description += address.substr(0, 34) + "...";
            else
                description += address;
            if (hasLabel)
                description += ")";
        }
        return description;
    }

    std::string formatTxToAddress(const TransactionRecord &rec, bool tooltip) const
    {
        switch (rec.type)
        {
        case TransactionRecord::RecvFromOther:
        case TransactionRecord::SendToOther:
            return rec.address;
        case TransactionRecord::RecvWithAddress:
        case TransactionRecord::SendToAddress:
        case TransactionRecord::Generated:
        case TransactionRecord::GeneratedDonation:
        case TransactionRecord::GeneratedContribution:
        case TransactionRecord::GeneratedSPECTRE:
        case TransactionRecord::GeneratedSPECTREDonation:
        case TransactionRecord::GeneratedSPECTREContribution:
        case TransactionRecord::RecvSpectre:
        case TransactionRecord::SendSpectre:
        case TransactionRecord::ConvertSPECTREtoXSPEC:
        case TransactionRecord::ConvertXSPECtoSPECTRE:
        case TransactionRecord::SendToSelfSPECTRE:
            return lookupAddress(rec.address, tooltip);
        default:
            return "(n/a)";
        }
    }

    // Qt::ForegroundRole of the ToAddress column, as QColor::name()
    std::string addressColor(const TransactionRecord &rec) const
    {
        if (!rec.status.countsForBalance && rec.status.status != TransactionStatus::Immature)
            return COLOR_UNCONFIRMED;
        switch (rec.type)
        {
        case TransactionRecord::RecvWithAddress:
        case TransactionRecord::SendToAddress:
        case TransactionRecord::Generated:
        case TransactionRecord::GeneratedDonation:
        case TransactionRecord::GeneratedContribution:
        case TransactionRecord::GeneratedSPECTRE:
        case TransactionRecord::GeneratedSPECTREDonation:
        case TransactionRecord::GeneratedSPECTREContribution:
        case TransactionRecord::RecvSpectre:
        case TransactionRecord::SendSpectre:
        case TransactionRecord::ConvertSPECTREtoXSPEC:
        case TransactionRecord::ConvertXSPECtoSPECTRE:
            if (labelForAddress(rec.address).empty())
                return COLOR_BAREADDRESS;
            break;
        case TransactionRecord::SendToSelf:
        case TransactionRecord::SendToSelfSPECTRE:
            return COLOR_BAREADDRESS;
        default:
            break;
        }
        return COLOR_NONE;
    }

    // Qt::ForegroundRole of the Amount column, as QColor::name()
    static std::string amountColor(const TransactionRecord &rec)
    {
        if (!rec.status.countsForBalance && rec.status.status != TransactionStatus::Immature)
            return COLOR_UNCONFIRMED;
        if (rec.credit + rec.debit < 0)
            return COLOR_NEGATIVE;
        return COLOR_NONE;
    }

    static std::string formatTxStatus(const TransactionRecord &rec)
    {
        const TransactionStatus &s = rec.status;
        switch (s.status)
        {
        case TransactionStatus::OpenUntilBlock:
            return "Open for " + plural(s.open_for, " more block", " more blocks");
        case TransactionStatus::OpenUntilDate:
            return "Open until " + dateTimeStr(s.open_for);
        case TransactionStatus::Offline:
            return "Offline";
        case TransactionStatus::Unconfirmed:
            return "Unconfirmed";
        case TransactionStatus::Confirming:
            return rec.currency == PRIVATE
                ? strprintf("Confirming (%d of %d required confirmations)", s.depth, MIN_ANON_SPEND_DEPTH)
                : strprintf("Confirming (%d of %d recommended confirmations)", s.depth, (int)TransactionRecord::RecommendedNumConfirmations);
        case TransactionStatus::Confirmed:
            return strprintf("Confirmed (%d confirmations)", s.depth);
        case TransactionStatus::Conflicted:
            return "Conflicted";
        case TransactionStatus::Immature:
            return strprintf("Immature (%d confirmations, will be available after %d)", s.depth, s.depth + s.matures_in);
        case TransactionStatus::MaturesWarning:
            return strprintf("Orphan %s stake, block was not received by any other nodes and will probably not be accepted!",
                             rec.currency == PRIVATE ? "ALIAS (private)" : "ALIAS (public)");
        case TransactionStatus::NotAccepted:
            return strprintf("Orphan %s stake, someone else submitted the block before you.",
                             rec.currency == PRIVATE ? "ALIAS (private)" : "ALIAS (public)");
        }
        return "";
    }

    std::string formatTooltip(const TransactionRecord &rec) const
    {
        if (rec.status.status == TransactionStatus::MaturesWarning || rec.status.status == TransactionStatus::NotAccepted)
            return formatTxStatus(rec);

        std::string tooltip = formatTxStatus(rec) + "\n" + getTypeLabel(rec.type);

        if (rec.type == TransactionRecord::RecvFromOther || rec.type == TransactionRecord::SendToOther ||
            rec.type == TransactionRecord::SendToAddress || rec.type == TransactionRecord::RecvWithAddress ||
            rec.type == TransactionRecord::SendSpectre || rec.type == TransactionRecord::RecvSpectre ||
            rec.type == TransactionRecord::SendToSelfSPECTRE ||
            rec.type == TransactionRecord::ConvertSPECTREtoXSPEC || rec.type == TransactionRecord::ConvertXSPECtoSPECTRE)
        {
            tooltip += " " + formatTxToAddress(rec, true);
        }
        return tooltip;
    }

    static std::string txStatusDecoration(const TransactionRecord &rec)
    {
        int64_t status_switch;
        int64_t confirmations = rec.status.depth;

        switch (rec.status.status)
        {
        case TransactionStatus::OpenUntilBlock:
        case TransactionStatus::OpenUntilDate:
            return "blue";
        case TransactionStatus::Offline:
            return "grey";
        case TransactionStatus::Immature:
        case TransactionStatus::Confirming:
            status_switch = (confirmations * 3) / (rec.status.status == TransactionStatus::Confirming ?
                        rec.currency == PRIVATE ? MIN_ANON_SPEND_DEPTH : TransactionRecord::RecommendedNumConfirmations :
                        Params().GetStakeMinConfirmations(rec.time)) + 1;
            switch (status_switch)
            {
                case 1: return "fa-clock-o grey";
                case 2: return "fa-clock-o lightgreen";
                default: return "fa-clock-o green";
            }
        case TransactionStatus::Confirmed:
            return "fa-check-circle green";
        case TransactionStatus::NotAccepted:
            return "fa-exclamation-triangle grey";
        case TransactionStatus::Conflicted:
            return "fa-exclamation-triangle red";
        default:
            return "fa-question-circle grey";
        }
    }

    Object toJSON(const TransactionRecord &rec) const
    {
        int64_t amount = rec.credit + rec.debit;
        std::string amountDisplay = formatAmount(amount);
        if (!rec.status.countsForBalance)
            amountDisplay = "[" + amountDisplay + "]";

        Object o;
        o.push_back(Pair("id", rec.getTxID()));
        o.push_back(Pair("txid", rec.hash.GetHex()));
        o.push_back(Pair("idx", rec.idx));
        o.push_back(Pair("time", rec.time));
        o.push_back(Pair("sort_key", rec.status.sortKey));
        o.push_back(Pair("type", (int)rec.type));
        o.push_back(Pair("type_short", getTypeShort(rec.type)));
        o.push_back(Pair("type_label", getTypeLabel(rec.type)));
        o.push_back(Pair("address", rec.address));
        o.push_back(Pair("address_display", formatTxToAddress(rec, false)));
        o.push_back(Pair("address_color", addressColor(rec)));
        o.push_back(Pair("label", labelForAddress(rec.address)));
        o.push_back(Pair("narration", rec.narration));
        o.push_back(Pair("debit", rec.debit));
        o.push_back(Pair("credit", rec.credit));
        o.push_back(Pair("amount", amount));
        o.push_back(Pair("amount_alias", ValueFromAmount(amount)));
        o.push_back(Pair("amount_display", amountDisplay));
        o.push_back(Pair("amount_color", amountColor(rec)));
        o.push_back(Pair("currency", rec.currency == PRIVATE ? "PRIVATE" : "PUBLIC"));
        o.push_back(Pair("status", (int)rec.status.status));
        o.push_back(Pair("status_text", formatTxStatus(rec)));
        o.push_back(Pair("tooltip", formatTooltip(rec)));
        o.push_back(Pair("depth", rec.status.depth));
        o.push_back(Pair("matures_in", rec.status.matures_in));
        o.push_back(Pair("open_for", rec.status.open_for));
        o.push_back(Pair("counts_for_balance", rec.status.countsForBalance));
        o.push_back(Pair("decoration", txStatusDecoration(rec)));
        return o;
    }

private:
    // guiconstants.h colours; COLOR_NONE is QColor().name() of an unset role
    static constexpr const char *COLOR_UNCONFIRMED = "#808080";
    static constexpr const char *COLOR_NEGATIVE = "#ff0000";
    static constexpr const char *COLOR_BAREADDRESS = "#8c8c8c";
    static constexpr const char *COLOR_NONE = "#000000";

    CWallet *wallet;
    std::map<std::string, std::string> table;
};

std::vector<TransactionRecord> walletRecords(CWallet *wallet, const CWalletTx &wtx)
{
    std::vector<TransactionRecord> records = decomposeTransaction(wallet, wtx);
    for (auto &rec : records)
        rec.updateStatus(wtx);
    return records;
}

// ---- TransactionDesc::toHTML ----

std::string explorer()
{
    return fTestNet ? "https://chainz.cryptoid.info/alias-test/" : "https://chainz.cryptoid.info/alias/";
}

bool addressLink(CWallet *wallet, const CTxDestination& destination, std::string& strHTML)
{
    CBitcoinAddress address(destination);
    if (!address.IsValid())
        return false;

    strHTML += "<a href='javascript:void(0);' onclick='bridge.urlClicked(\"" + explorer() + "address.dws?" + HtmlEscape(address.ToString()) + "\");'>" +
            ((wallet->mapAddressBook.count(destination) && !wallet->mapAddressBook[destination].empty()) ?
                 HtmlEscape(wallet->mapAddressBook[destination]) : HtmlEscape(address.ToString())) +
            "</a>";
    return true;
}

std::string FormatTxStatus(const CWalletTx& wtx)
{
    AssertLockHeld(cs_main);
    if (!wtx.IsFinal())
    {
        if (wtx.nLockTime < LOCKTIME_THRESHOLD)
            return "Open for " + plural(nBestHeight - wtx.nLockTime, " block", " blocks");
        else
            return "Open until " + dateTimeStr(wtx.nLockTime);
    }

    int nDepth = wtx.GetDepthInMainChain();
    if (nDepth < 0)
        return "conflicted";
    else if (GetAdjustedTime() - wtx.nTimeReceived > 2 * 60 && wtx.GetRequestCount() == 0)
        return strprintf("%d/offline", nDepth);
    else if (nDepth < 10)
        return strprintf("%d/unconfirmed", nDepth);
    else
        return strprintf("%d confirmations", nDepth);
}

void htmlSubAddresses(CWallet *wallet, std::string& strHTML, const std::vector<CTxDestination>& destSubs)
{
    for (const auto& destination : destSubs)
    {
        std::string strAddress;
        if (addressLink(wallet, destination, strAddress))
            strHTML += "<dt>-</dt><dd>" + strAddress + "</dd>";
    }
}

void htmlAddress(CWallet *wallet, std::string& strHTML, const CTxDestination& destination, const std::vector<CTxDestination>& destSubs,
                 const std::string& narration, bool& narrationHandled)
{
    if (destination.type() == typeid(CStealthAddress))
    {
        CStealthAddress stealthAddress = boost::get<CStealthAddress>(destination);
        if (!stealthAddress.label.empty())
            strHTML += HtmlEscape(stealthAddress.label) + "<br>";
        strHTML += HtmlEscape(stealthAddress.Encoded()) + "<br>";
        htmlSubAddresses(wallet, strHTML, destSubs);

        narrationHandled = true;
        if (!narration.empty())
            strHTML += "<dt><b>Note:</b></dt><dd>" + HtmlEscape(narration) + "</dd>";
    }
    else if (addressLink(wallet, destination, strHTML))
    {
        strHTML += "</dd>";
        narrationHandled = true;
        if (!narration.empty())
            strHTML += "<dt><b>Note:</b></dt><dd>" + HtmlEscape(narration) + "</dd>";
    }
    else
        strHTML += "unknown</dd>";
}

void htmlEntry(CWallet *wallet, const CWalletTx &wtx, std::string& strHTML, bool debit, const CTxDestinationDetail& d, bool& narrationHandled)
{
    const char *title = debit ? !wtx.IsCoinStake() ? "Debit" : wtx.GetDepthAndHeightInMainChain().second % 6 == 0 ? "Contributed" : "Donated" :
                                wtx.IsCoinBase() ? "Mined" : wtx.IsCoinStake() ? "Staked" : "Credit";
    strHTML += "<hr/><dl>";
    strHTML += std::string("<dt><b>") + title + ":</b></dt><dd>";
    strHTML += formatWithUnitCurrency(debit ? -d.amount : d.amount, d.currency) + "</dd>";
    strHTML += std::string("<dt><b>") + (debit ? "Sent to" : "With") + ":</b></dt><dd>";

    htmlAddress(wallet, strHTML, d.address, d.currency == PUBLIC ? d.vAddressElements : std::vector<CTxDestination>(), d.narration, narrationHandled);

    strHTML += "</dl>";
}

void htmlSelfEntry(CWallet *wallet, const CWalletTx &wtx, std::string& strHTML, const Currency& sCurrency, const CTxDestinationDetail& d, bool& narrationHandled)
{
    strHTML += "<hr/><dl>";
    if (sCurrency == d.currency)
    {
        strHTML += std::string("<dt><b>") + (wtx.IsCoinBase() ? "Mined" : wtx.IsCoinStake() ? "Staked" : "Sent to self") + ":</b></dt><dd>";
        strHTML += formatWithUnitCurrency(d.amount, d.currency) + "</dd>";
    }
    else if (sCurrency == PUBLIC && d.currency == PRIVATE)
        strHTML += "<dt><b>Converted:</b></dt><dd>" + formatWithUnit(d.amount) + " from public to private</dd>";
    else
        strHTML += "<dt><b>Converted:</b></dt><dd>" + formatWithUnit(d.amount) + " from private to public</dd>";

    strHTML += "<dt><b>Address:</b></dt><dd>";

    htmlAddress(wallet, strHTML, d.address, d.currency == PUBLIC ? d.vAddressElements : std::vector<CTxDestination>(), d.narration, narrationHandled);

    strHTML += "</dl>";
}

std::string toHTML(CWallet *wallet, CWalletTx &wtx)
{
    std::string strHTML;
    strHTML.reserve(4000);
    strHTML += "<html><font face='Montserrat, sans-serif'>";

    int64_t nTime = wtx.GetTxTime();
    int64_t nCredit = wtx.GetCredit();
    int64_t nDebit = wtx.GetDebit();
    int64_t nNet = nCredit - nDebit;

    std::string txid = wtx.GetHash().ToString();
    strHTML += "<b>Transaction ID:</b> <a href='javascript:void(0);' onclick='bridge.urlClicked(\"" + explorer() + "tx.dws?" + txid + "\");'>" + txid + "</a><br>";
    if (wtx.hashBlock != 0)
    {
        std::string blockHash = wtx.hashBlock.GetHex();
        strHTML += "<b>Block Hash:</b> <a href='javascript:void(0);' onclick='bridge.urlClicked(\"" + explorer() + "block.dws?" + blockHash + "\");'>" + blockHash + "</a><br>";
    }

    strHTML += "<b>Status:</b> " + FormatTxStatus(wtx);
    int nRequests = wtx.GetRequestCount();
    if (nRequests != -1)
    {
        if (nRequests == 0)
            strHTML += ", has not been successfully broadcast yet";
        else if (nRequests > 0)
            strHTML += ", broadcast through " + plural(nRequests, " node", " nodes");
    }

    strHTML += "<br>";

    strHTML += "<b>Date:</b> " + (nTime ? dateTimeStr(nTime) : "") + "<br>";

    bool narrationHandled = false;

    // CoinBase/CoinStake
    if (wtx.IsCoinBase() || wtx.IsCoinStake())
    {
        strHTML += "<b>Source:</b> Generated<br>";
        if (nCredit == 0)
        {
            int64_t nUnmatured = 0;
            for (const CTxOut& txout : wtx.vout)
                nUnmatured += txout.IsAnonOutput() ? wallet->GetSpectreCredit(txout) : wallet->GetCredit(txout);
            strHTML += "<b>Credit:</b> ";
            if (wtx.IsInMainChain())
            {
                strHTML += formatWithUnit(nUnmatured);
                strHTML += wtx.IsAnonCoinStake() ? " (private)" : " (public)";
                strHTML += " (matures in " + plural(wtx.GetBlocksToMaturity(), " more block", " more blocks") + ")";
            }
            else
                strHTML += "(not accepted)";
            strHTML += "<br>";
        }
    }

    int64_t allFee;
    std::string strSentAccount;
    std::list<CTxDestinationDetail> listReceived;
    std::list<CTxDestinationDetail> listSent;

    wtx.GetDestinationDetails(listReceived, listSent, allFee, strSentAccount);

    if (listSent.size() > 0 && allFee > 0)
        strHTML += "<b>Transaction fee:</b> " + formatWithUnitCurrency(-allFee, listSent.front().currency) + "<br>";

    Currency netCurrency = PUBLIC;
    if (listSent.size() > 0)
        netCurrency = listSent.front().currency;
    else if (listReceived.size() > 0)
        netCurrency = listReceived.front().currency;

    if (wtx.GetBlocksToMaturity() == 0)
        strHTML += "<b>Net amount:</b> " + formatWithUnitCurrency(nNet, netCurrency, true) + "<br>";

    if (!(wtx.IsCoinBase() || wtx.IsCoinStake()) && listReceived.size() > 0 && listSent.size() > 0)
    {
        // Transfer within account
        const Currency sCurrency = listSent.front().currency;
        for (const auto & destination : listReceived)
            htmlSelfEntry(wallet, wtx, strHTML, sCurrency, destination, narrationHandled);
    }
    else
    {
        for (const auto & destination : listReceived)
            htmlEntry(wallet, wtx, strHTML, false, destination, narrationHandled);
        for (const auto & destination : listSent)
        {
            if (wtx.IsCoinStake())
            {
                // only add contributions/donations
                std::string strAddress = CBitcoinAddress(destination.address).ToString();
                if (strAddress != Params().GetDevContributionAddress() && strAddress != Params().GetSupplyIncreaseAddress())
                    continue;
            }
            htmlEntry(wallet, wtx, strHTML, true, destination, narrationHandled);
        }
    }

    // Message
    if (wtx.mapValue.count("message") && !wtx.mapValue["message"].empty())
        strHTML += "<br><b>Message:</b><br>" + HtmlEscape(wtx.mapValue["message"], true) + "<br>";
    if (wtx.mapValue.count("comment") && !wtx.mapValue["comment"].empty())
        strHTML += "<br><b>Comment:</b><br>" + HtmlEscape(wtx.mapValue["comment"], true) + "<br>";
    if (wtx.mapValue.count("to") && !wtx.mapValue["to"].empty())
        strHTML += "<br><b>Comment-To:</b><br>" + HtmlEscape(wtx.mapValue["to"], true) + "<br>";

    if (!narrationHandled)
    {
        char cbuf[256];
        for (uint32_t k = 0; k < wtx.vout.size(); ++k)
        {
            snprintf(cbuf, sizeof(cbuf), "n_%d", k);
            if (wtx.mapValue.count(cbuf) && !wtx.mapValue[cbuf].empty())
                strHTML += std::string("<br><b>") + cbuf + ":</b> " + HtmlEscape(wtx.mapValue[cbuf], true) + "<br>";
        }
    }

    if (wtx.IsCoinBase() || wtx.IsCoinStake())
        strHTML += "<br>Generated coins must mature 450 blocks before they can be spent. When you generated this block, it was broadcast to the network to be added to the block chain. If it fails to get into the chain, its state will change to \"not accepted\" and it won't be spendable. This may occasionally happen if another node generates a block within a few seconds of yours.<br>";

    // Debug view
    if (fDebug)
    {
        strHTML += "<hr>Debug information<br><br>";
        for (const CTxIn& txin : wtx.vin)
            if (wallet->IsMine(txin))
                strHTML += "<b>Debit:</b> " + formatWithUnit(-wallet->GetDebit(txin)) + "<br>";
        for (const CTxOut& txout : wtx.vout)
            if (wallet->IsMine(txout))
                strHTML += "<b>Credit:</b> " + formatWithUnit(wallet->GetCredit(txout)) + "<br>";

        strHTML += "<br><b>Transaction:</b><br>";
        strHTML += HtmlEscape(wtx.ToString(), true);

        CTxDB txdb("r"); // To fetch source txouts

        strHTML += "<br><b>Inputs:</b>";
        strHTML += "<ul>";

        for (const CTxIn& txin : wtx.vin)
        {
            COutPoint prevout = txin.prevout;

            if (wtx.nVersion == ANON_TXN_VERSION && txin.IsAnonInput())
            {
                std::vector<uint8_t> vchImage;
                txin.ExtractKeyImage(vchImage);
                int nRingSize = txin.ExtractRingSize();

                std::string sCoinValue;
                CKeyImageSpent ski;
                bool fInMemPool;
                if (GetKeyImage(&txdb, vchImage, ski, fInMemPool))
                    sCoinValue = strprintf("%f", (double)ski.nValue / (double)COIN);
                else
                    sCoinValue = "spend not in chain!";

                strHTML += "<li>Anon Coin - value: " + HtmlEscape(sCoinValue) + ", ring size: " + HtmlEscape(itostr(nRingSize)) + ", keyimage: " + HtmlEscape(HexStr(vchImage)) + "</li>";
                continue;
            }

            CTransaction prev;
            if (txdb.ReadDiskTx(prevout.hash, prev) && prevout.n < prev.vout.size())
            {
                strHTML += "<li>";
                const CTxOut &vout = prev.vout[prevout.n];
                CTxDestination address;
                if (ExtractDestination(vout.scriptPubKey, address))
                    addressLink(wallet, address, strHTML);

                strHTML += " Amount=" + formatWithUnit(vout.nValue);
                strHTML += std::string(" IsMine=") + (wallet->IsMine(vout) ? "true" : "false") + "</li>";
            }
        }

        strHTML += "</ul>";
    }

    strHTML += "</font></html>";
    return strHTML;
}

} // namespace

Value listtransactionrecords(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 2)
        throw std::runtime_error(
            "listtransactionrecords [count=10] [from=0]\n"
            "Returns up to [count] wallet transaction records, skipping the first [from].\n"
            "Records are built like the 4.4.1 wallet's transaction table (one record per\n"
            "payee, fee folded into the first debit record) and are ordered like that table:\n"
            "by its status sort key, descending (newest tx time first).");

    int nCount = params.size() > 0 ? params[0].get_int() : 10;
    int nFrom = params.size() > 1 ? params[1].get_int() : 0;
    if (nCount < 0)
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Negative count");
    if (nFrom < 0)
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Negative from");

    LOCK2(cs_main, pwalletMain->cs_wallet);

    // mapWallet is ordered by hash, like the 4.4.1 model; stable_sort keeps that order on equal keys
    std::vector<TransactionRecord> records;
    for (const auto &item : pwalletMain->mapWallet)
    {
        if (!showTransaction(item.second))
            continue;
        std::vector<TransactionRecord> parts = walletRecords(pwalletMain, item.second);
        records.insert(records.end(), parts.begin(), parts.end());
    }
    std::stable_sort(records.begin(), records.end(), [](const TransactionRecord &a, const TransactionRecord &b) {
        return a.status.sortKey > b.status.sortKey;
    });

    RecordFormatter formatter(pwalletMain);
    Array ret;
    for (size_t i = nFrom; i < records.size() && ret.size() < (size_t)nCount; ++i)
        ret.push_back(formatter.toJSON(records[i]));
    return ret;
}

Value gettransactiondesc(const Array& params, bool fHelp)
{
    if (fHelp || params.size() != 1)
        throw std::runtime_error(
            "gettransactiondesc <id>\n"
            "Returns {\"html\": ...}, the 4.4.1 wallet's transaction detail view.\n"
            "<id> is a record id (\"txid-idx\" from listtransactionrecords) or a txid.");

    std::string strId = params[0].get_str();
    std::string strHash = strId.substr(0, 64);
    bool fHasIdx = strId.size() > 64;
    if (strHash.size() != 64 || !IsHex(strHash) || (fHasIdx && strId[64] != '-'))
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid transaction id");

    uint256 hash;
    hash.SetHex(strHash);

    LOCK2(cs_main, pwalletMain->cs_wallet);

    auto mi = pwalletMain->mapWallet.find(hash);
    if (mi == pwalletMain->mapWallet.end() || !showTransaction(mi->second))
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid or non-wallet transaction id");

    if (fHasIdx)
    {
        bool fFound = false;
        for (const auto &rec : decomposeTransaction(pwalletMain, mi->second))
            if (rec.getTxID() == strId)
                fFound = true;
        if (!fFound)
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid or non-wallet transaction id");
    }

    CWalletTx wtx = mi->second;
    Object result;
    result.push_back(Pair("html", toHTML(pwalletMain, wtx)));
    return result;
}

// ---- Wallet management (4.4.1 SpectreBridge mnemonic / ext key functions) ----
// Each action returns the map 4.4.1 emitted to the UI; failures are reported in "error_msg", not thrown.

namespace {

std::string paramString(const Value &v)
{
    switch (v.type())
    {
    case str_type:  return v.get_str();
    case int_type:  return strprintf("%d", v.get_int64());
    case bool_type: return v.get_bool() ? "true" : "false";
    default:        throw JSONRPCError(RPC_TYPE_ERROR, "Expected string, number or bool");
    }
}

// QString::toInt: whole string must be an integer, otherwise 0
int64_t paramInt(const Value &v)
{
    if (v.type() == int_type)
        return v.get_int64();
    std::string s = paramString(v);
    char *end = nullptr;
    long long n = strtoll(s.c_str(), &end, 10);
    return (s.empty() || *end != '\0') ? 0 : n;
}

bool paramBool(const Value &v)
{
    if (v.type() == bool_type)
        return v.get_bool();
    std::string s = paramString(v);
    return s == "true" || s == "1";
}

Object errorResult(const std::string &msg)
{
    Object result;
    result.push_back(Pair("error_msg", msg));
    return result;
}

Object getNewMnemonic(const std::string &sPassword, int nLanguage)
{
    int nBytesEntropy = 32;
    std::string sError;
    std::vector<uint8_t> vEntropy(nBytesEntropy);
    std::vector<uint8_t> vSeed;
    std::string sMnemonic;
    CExtKey ekMaster;

    // MnemonicEncode accepts WLL_MAX and then reads past its word lists, which crashes the daemon
    if (nLanguage < 1 || nLanguage >= WLL_MAX)
        return errorResult("MnemonicEncode failed Unknown language.");

    RandAddSeedPerfmon();
    for (uint32_t i = 0; i < MAX_DERIVE_TRIES; ++i)
    {
        if (1 != RAND_bytes(&vEntropy[0], nBytesEntropy))
            throw std::runtime_error("RAND_bytes failed.");

        if (0 != MnemonicEncode(nLanguage, vEntropy, sMnemonic, sError))
            return errorResult(strprintf("MnemonicEncode failed %s.", sError.c_str()));

        if (0 != MnemonicToSeed(sMnemonic, sPassword, vSeed))
            return errorResult("MnemonicToSeed failed.");

        ekMaster.SetMaster(&vSeed[0], vSeed.size());
        if (ekMaster.IsValid())
            break;
    }

    Object result = errorResult("");
    result.push_back(Pair("mnemonic", sMnemonic));
    return result;
}

Object extKeySetMaster(const std::string &sInKey)
{
    if (sInKey.empty())
        return errorResult("Must specify ext key or id.");

    CKeyID idNewMaster;
    CExtKey58 eKey58;
    CBitcoinAddress addr;

    if (addr.SetString(sInKey)
        && addr.IsValid(CChainParams::EXT_KEY_HASH)
        && addr.GetKeyID(idNewMaster, CChainParams::EXT_KEY_HASH))
    {
        // idNewMaster is set
    } else
    if (eKey58.Set58(sInKey.c_str()) == 0)
        idNewMaster = eKey58.GetKey().GetID();
    else
        return errorResult("Invalid key: " + sInKey);

    CWalletDB wdb(pwalletMain->strWalletFile, "r+");
    if (!wdb.TxnBegin())
        return errorResult("TxnBegin failed.");

    int rv;
    if (0 != (rv = pwalletMain->ExtKeySetMaster(&wdb, idNewMaster)))
    {
        wdb.TxnAbort();
        return errorResult(strprintf("ExtKeySetMaster failed, %s.", ExtKeyGetString(rv)));
    }
    if (!wdb.TxnCommit())
        return errorResult("TxnCommit failed.");

    Object result = errorResult("");
    result.push_back(Pair("result", "Success."));
    return result;
}

Object extKeySetDefault(const std::string &sInKey)
{
    if (sInKey.empty())
        return errorResult("Must specify ext key or id.");

    // As in 4.4.1, an unparsable id leaves idNewDefault zero and fails as "Account not in wallet."
    CKeyID idNewDefault;
    CBitcoinAddress addr;
    addr.SetString(sInKey);
    addr.GetKeyID(idNewDefault, CChainParams::EXT_ACC_HASH);

    CWalletDB wdb(pwalletMain->strWalletFile, "r+");
    if (!wdb.TxnBegin())
        return errorResult("TxnBegin failed.");

    CExtKeyAccount *sea = new CExtKeyAccount();
    if (!wdb.ReadExtAccount(idNewDefault, *sea))
    {
        delete sea;
        wdb.TxnAbort();
        return errorResult("Account not in wallet.");
    }

    if (!wdb.WriteNamedExtKeyId("defaultAccount", idNewDefault))
    {
        delete sea;
        wdb.TxnAbort();
        return errorResult("WriteNamedExtKeyId failed.");
    }
    if (!wdb.TxnCommit())
    {
        delete sea;
        return errorResult("TxnCommit failed.");
    }

    pwalletMain->idDefaultAccount = idNewDefault;

    if (pwalletMain->mapExtAccounts.find(idNewDefault) == pwalletMain->mapExtAccounts.end())
        pwalletMain->mapExtAccounts[idNewDefault] = sea;
    else
        delete sea;

    Object result;
    result.push_back(Pair("result", "Success."));
    result.push_back(Pair("error_msg", ""));
    return result;
}

// isActive is the account's current state from the UI: "false" sets EAF_ACTIVE, anything else clears it.
// Only the wallet db is written, like 4.4.1, and only when isActive is non-empty (4.4.1's `isActive > 0`).
Object extKeySetActive(const std::string &sInKey, const std::string &isActive)
{
    if (sInKey.empty())
        return errorResult("Must specify ext key or id.");

    CBitcoinAddress addr;
    CKeyID id;
    if (!addr.SetString(sInKey))
        return errorResult("Invalid key or account id.");

    bool fAccount = false;
    bool fKey = false;
    if (addr.IsValid(CChainParams::EXT_KEY_HASH) && addr.GetKeyID(id, CChainParams::EXT_KEY_HASH))
        fKey = true;
    else
    if (addr.IsValid(CChainParams::EXT_ACC_HASH) && addr.GetKeyID(id, CChainParams::EXT_ACC_HASH))
        fAccount = true;
    else
        return errorResult("Invalid key or account id.");

    CWalletDB wdb(pwalletMain->strWalletFile, "r+");
    if (!wdb.TxnBegin())
        return errorResult("TxnBegin failed.");

    if (fKey)
    {
        CStoredExtKey sek;
        if (!wdb.ReadExtKey(id, sek))
        {
            wdb.TxnAbort();
            return errorResult("Account not in wallet.");
        }
        if (isActive == "false")
            sek.nFlags |= EAF_ACTIVE;
        else
            sek.nFlags &= ~EAF_ACTIVE;

        if (!isActive.empty() && !wdb.WriteExtKey(id, sek))
        {
            wdb.TxnAbort();
            return errorResult("Write failed.");
        }
    }

    if (fAccount)
    {
        CExtKeyAccount sea;
        if (!wdb.ReadExtAccount(id, sea))
        {
            wdb.TxnAbort();
            return errorResult("Account not in wallet.");
        }
        if (isActive == "false")
            sea.nFlags |= EAF_ACTIVE;
        else
            sea.nFlags &= ~EAF_ACTIVE;

        if (!isActive.empty() && !wdb.WriteExtAccount(id, sea))
        {
            wdb.TxnAbort();
            return errorResult("Write failed.");
        }
    }

    if (!wdb.TxnCommit())
        return errorResult("TxnCommit failed.");

    Object result = errorResult("");
    result.push_back(Pair("result", "Success."));
    return result;
}

// AddressTableModel::addRow(Receive, ...) for AT_Normal / AT_Stealth; errors are ignored like 4.4.1's newAddress
void newReceiveAddress(std::string strLabel, bool fStealth)
{
    if (fStealth)
    {
        CEKAStealthKey aks;
        pwalletMain->NewStealthKeyFromAccount(strLabel, aks);
        return;
    }
    CPubKey newKey;
    if (0 != pwalletMain->NewKeyFromAccount(newKey))
        return;
    pwalletMain->SetAddressBookName(CBitcoinAddress(newKey.GetID()).Get(), strLabel, NULL, true, true);
}

Object extKeyImport(const std::string &sInKey, const std::string &sLabel, bool fBip44, uint64_t nCreateTime)
{
    CStoredExtKey sek;
    sek.sLabel = sLabel;

    std::vector<uint8_t> v;
    sek.mapValue[EKVT_CREATED_AT] = SetCompressedInt64(v, nCreateTime ? nCreateTime : GetTime());

    CExtKey58 eKey58;
    if (eKey58.Set58(sInKey.c_str()) != 0)
        return errorResult("Import failed - Invalid key.");
    if (!eKey58.IsValid(CChainParams::EXT_SECRET_KEY) && !eKey58.IsValid(CChainParams::EXT_PUBLIC_KEY_BTC))
        return errorResult("Import failed - Key must begin with Alias prefix.");
    sek.kp = eKey58.GetKey();

    {
        CWalletDB wdb(pwalletMain->strWalletFile, "r+");
        if (!wdb.TxnBegin())
            return errorResult("TxnBegin failed.");
        int rv;
        if (0 != (rv = pwalletMain->ExtKeyImportLoose(&wdb, sek, fBip44, fBip44)))
        {
            wdb.TxnAbort();
            return errorResult(strprintf("ExtKeyImportLoose failed, %s", ExtKeyGetString(rv)));
        }
        if (!wdb.TxnCommit())
            return errorResult("TxnCommit failed.");
    }

    // set new key as master
    if (fBip44)
    {
        CExtKey ekDerived;
        sek.kp.Derive(ekDerived, BIP44_PURPOSE);
        ekDerived.Derive(ekDerived, Params().BIP44ID());
        sek.kp = ekDerived;
    }
    extKeySetMaster(sek.GetIDString58());

    CExtKeyAccount *sea = new CExtKeyAccount();
    {
        std::string sPath = "";
        CWalletDB wdb(pwalletMain->strWalletFile, "r+");
        if (!wdb.TxnBegin())
            throw std::runtime_error("TxnBegin failed.");

        // 4.4.1 recorded this failure but overwrote it with "" below, so the UI never saw it
        if (pwalletMain->ExtKeyDeriveNewAccount(&wdb, sea, sek.sLabel, sPath) != 0)
            wdb.TxnAbort();
        else
        if (!wdb.TxnCommit())
            return errorResult("TxnCommit failed!");
    }

    extKeySetDefault(sea->GetIDString58());

    newReceiveAddress(sLabel + (sLabel.empty() ? "" : " ") + "default", false);
    newReceiveAddress(sLabel + (sLabel.empty() ? "" : " ") + "default Stealth", true);

    return errorResult("");
}

Object importFromMnemonic(const std::string &sMnemonic, const std::string &sPassword, const std::string &sLabel, bool fBip44, uint64_t nCreateTime)
{
    std::string sError;
    std::vector<uint8_t> vEntropy;
    std::vector<uint8_t> vSeed;

    // decode to determine validity of mnemonic
    if (0 != MnemonicDecode(-1, sMnemonic, vEntropy, sError))
        return errorResult(strprintf("MnemonicDecode failed %s.", sError.c_str()));

    if (0 != MnemonicToSeed(sMnemonic, sPassword, vSeed))
        return errorResult("MnemonicToSeed failed.");

    CExtKey ekMaster;
    CExtKey58 eKey58;
    ekMaster.SetMaster(&vSeed[0], vSeed.size());

    if (!ekMaster.IsValid())
        return errorResult("Invalid key.");

    eKey58.SetKey(ekMaster, CChainParams::EXT_SECRET_KEY);
    return extKeyImport(eKey58.ToString(), sLabel, fBip44, nCreateTime);
}

uint32_t reversePlace(uint8_t *p)
{
    uint32_t rv = 0;
    for (int i = 0; i < 4; ++i)
        rv |= (uint32_t) *(p+i) << (8 * (3-i));
    return rv;
}

Object KeyInfo(CKeyID &idMaster, CKeyID &idKey, CStoredExtKey &sek, int nShowKeys)
{
    CExtKey58 eKey58;
    bool fBip44Root = false;
    Object obj;

    obj.push_back(Pair("type", "Loose"));
    obj.push_back(Pair("active", sek.nFlags & EAF_ACTIVE ? "true" : "false"));
    obj.push_back(Pair("receive_on", sek.nFlags & EAF_RECEIVE_ON ? "true" : "false"));
    obj.push_back(Pair("encrypted", sek.nFlags & EAF_IS_CRYPTED ? "true" : "false"));
    obj.push_back(Pair("label", sek.sLabel));

    if (reversePlace(&sek.kp.vchFingerprint[0]) == 0)
    {
        obj.push_back(Pair("path", "Root"));
    } else
    {
        mapEKValue_t::iterator mi = sek.mapValue.find(EKVT_PATH);
        if (mi != sek.mapValue.end())
        {
            std::string sPath;
            if (0 == PathToString(mi->second, sPath, 'h'))
                obj.push_back(Pair("path", sPath));
        }
    }

    mapEKValue_t::iterator mi = sek.mapValue.find(EKVT_KEY_TYPE);
    if (mi != sek.mapValue.end())
    {
        uint8_t type = EKT_MAX_TYPES;
        if (mi->second.size() == 1)
            type = mi->second[0];

        std::string sType;
        switch (type)
        {
            case EKT_MASTER      : sType = "Master"; break;
            case EKT_BIP44_MASTER:
                sType = "BIP44 Key";
                fBip44Root = true;
                break;
            default              : sType = "Unknown"; break;
        }
        obj.push_back(Pair("key_type", sType));
    }

    if (idMaster == idKey)
        obj.push_back(Pair("current_master", "true"));

    CBitcoinAddress addr;
    mi = sek.mapValue.find(EKVT_ROOT_ID);
    if (mi != sek.mapValue.end())
    {
        CKeyID idRoot;
        if (GetCKeyID(mi->second, idRoot))
        {
            addr.Set(idRoot, CChainParams::EXT_KEY_HASH);
            obj.push_back(Pair("root_key_id", addr.ToString()));
        } else
            obj.push_back(Pair("root_key_id", "malformed"));
    }

    mi = sek.mapValue.find(EKVT_CREATED_AT);
    if (mi != sek.mapValue.end())
    {
        int64_t nCreatedAt;
        GetCompressedInt64(mi->second, (uint64_t&)nCreatedAt);
        obj.push_back(Pair("created_at", strprintf("%d", nCreatedAt)));
    }

    addr.Set(idKey, CChainParams::EXT_KEY_HASH);
    obj.push_back(Pair("id", addr.ToString()));

    if (nShowKeys > 1 && pwalletMain->ExtKeyUnlock(&sek) == 0)
    {
        if (fBip44Root)
            eKey58.SetKey(sek.kp, CChainParams::EXT_SECRET_KEY_BTC);
        else
            eKey58.SetKeyV(sek.kp);
        obj.push_back(Pair("evkey", eKey58.ToString()));
    }

    if (nShowKeys > 0)
    {
        if (fBip44Root)
            eKey58.SetKey(sek.kp, CChainParams::EXT_PUBLIC_KEY_BTC);
        else
            eKey58.SetKeyP(sek.kp);
        obj.push_back(Pair("epkey", eKey58.ToString()));
    }

    obj.push_back(Pair("num_derives", strprintf("%u", sek.nGenerated)));
    obj.push_back(Pair("num_derives_hardened", strprintf("%u", sek.nHGenerated)));
    return obj;
}

Object AccountInfo(CExtKeyAccount *pa, int nShowKeys)
{
    CExtKey58 eKey58;
    Object obj;

    obj.push_back(Pair("type", "Account"));
    obj.push_back(Pair("active", pa->nFlags & EAF_ACTIVE ? "true" : "false"));
    obj.push_back(Pair("label", pa->sLabel));

    if (pwalletMain->idDefaultAccount == pa->GetID())
        obj.push_back(Pair("default_account", "true"));

    mapEKValue_t::iterator mi = pa->mapValue.find(EKVT_CREATED_AT);
    if (mi != pa->mapValue.end())
    {
        int64_t nCreatedAt;
        GetCompressedInt64(mi->second, (uint64_t&)nCreatedAt);
        obj.push_back(Pair("created_at", DateTimeStrFormat("%x %H:%M:%S", nCreatedAt)));
    }

    obj.push_back(Pair("id", pa->GetIDString58()));
    obj.push_back(Pair("has_secret", pa->nFlags & EAF_HAVE_SECRET ? "true" : "false"));

    CStoredExtKey *sekAccount = pa->ChainAccount();
    if (!sekAccount)
    {
        obj.push_back(Pair("error", "chain account not set."));
        return obj;
    }

    CBitcoinAddress addr;
    addr.Set(pa->idMaster, CChainParams::EXT_KEY_HASH);
    obj.push_back(Pair("root_key_id", addr.ToString()));

    mi = sekAccount->mapValue.find(EKVT_PATH);
    if (mi != sekAccount->mapValue.end())
    {
        std::string sPath;
        if (0 == PathToString(mi->second, sPath, 'h'))
            obj.push_back(Pair("path", sPath));
    }

    if (pa->nFlags & EAF_HAVE_SECRET && nShowKeys > 1 && pwalletMain->ExtKeyUnlock(sekAccount) == 0)
    {
        eKey58.SetKeyV(sekAccount->kp);
        obj.push_back(Pair("evkey", eKey58.ToString()));
    }

    if (nShowKeys > 0)
    {
        eKey58.SetKeyP(sekAccount->kp);
        obj.push_back(Pair("epkey", eKey58.ToString()));
    }

    if (pa->nActiveExternal < pa->vExtKeys.size())
    {
        CStoredExtKey *sekE = pa->vExtKeys[pa->nActiveExternal];
        if (nShowKeys > 0)
        {
            eKey58.SetKeyP(sekE->kp);
            obj.push_back(Pair("external_chain", eKey58.ToString()));
        }
        obj.push_back(Pair("num_derives_external", strprintf("%u", sekE->nGenerated)));
        obj.push_back(Pair("num_derives_external_h", strprintf("%u", sekE->nHGenerated)));
    }

    if (pa->nActiveInternal < pa->vExtKeys.size())
    {
        CStoredExtKey *sekI = pa->vExtKeys[pa->nActiveInternal];
        if (nShowKeys > 0)
        {
            eKey58.SetKeyP(sekI->kp);
            obj.push_back(Pair("internal_chain", eKey58.ToString()));
        }
        obj.push_back(Pair("num_derives_internal", strprintf("%u", sekI->nGenerated)));
        obj.push_back(Pair("num_derives_internal_h", strprintf("%u", sekI->nHGenerated)));
    }

    if (pa->nActiveStealth < pa->vExtKeys.size())
    {
        CStoredExtKey *sekS = pa->vExtKeys[pa->nActiveStealth];
        obj.push_back(Pair("num_derives_stealth", strprintf("%u", sekS->nGenerated)));
        obj.push_back(Pair("num_derives_stealth_h", strprintf("%u", sekS->nHGenerated)));
    }

    return obj;
}

// GUIListExtCallback: entries keyed "1", "2", ... in db order
class UIListExtCallback : public LoopExtKeyCallback
{
public:
    explicit UIListExtCallback(int nShowKeys) : nShowKeys(nShowKeys)
    {
        if (pwalletMain->pEkMaster)
            idMaster = pwalletMain->pEkMaster->GetID();
    }

    int ProcessKey(CKeyID &id, CStoredExtKey &sek) override
    {
        result.push_back(Pair(strprintf("%d", ++nItems), KeyInfo(idMaster, id, sek, nShowKeys)));
        return 0;
    }

    int ProcessAccount(CKeyID &id, CExtKeyAccount &sea) override
    {
        result.push_back(Pair(strprintf("%d", ++nItems), AccountInfo(&sea, nShowKeys)));
        return 0;
    }

    Object result;

private:
    int nItems = 0;
    int nShowKeys;
    CKeyID idMaster;
};

} // namespace

Value walletmanagement(const Array& params, bool fHelp)
{
    static const std::map<std::string, size_t> mapArgs = {
        {"newmnemonic", 3}, {"importmnemonic", 6}, {"accountlist", 1}, {"keylist", 1},
        {"setdefault", 2}, {"setmaster", 2}, {"setactive", 3}};

    std::string sAction = params.size() > 0 ? paramString(params[0]) : "";
    auto it = mapArgs.find(sAction);
    if (fHelp || it == mapArgs.end() || params.size() != it->second)
        throw std::runtime_error(
            "walletmanagement <action> ...\n"
            "The 4.4.1 wallet management functions. Returns the map 4.4.1 sent to its UI;\n"
            "\"error_msg\" is always present and \"\" on success.\n"
            "  newmnemonic <password> <language>\n"
            "  importmnemonic <mnemonic> <password> <label> <bip44> <createtime>\n"
            "  accountlist\n"
            "  keylist\n"
            "  setdefault <accountid>\n"
            "  setmaster <keyid>\n"
            "  setactive <id> <isActive>   (isActive is the current state: \"false\" activates, else deactivates)");

    if (sAction == "newmnemonic")
        return getNewMnemonic(paramString(params[1]), paramInt(params[2]));

    if (sAction == "importmnemonic")
    {
        EnsureWalletIsUnlocked();
        return importFromMnemonic(paramString(params[1]), paramString(params[2]), paramString(params[3]),
                                  paramBool(params[4]), paramInt(params[5]));
    }

    if (sAction == "accountlist" || sAction == "keylist")
    {
        UIListExtCallback extKeys(10);
        if (sAction == "accountlist")
            LoopExtAccountsInDB(true, extKeys);
        else
            LoopExtKeysInDB(true, false, extKeys);
        return extKeys.result;
    }

    if (sAction == "setdefault")
        return extKeySetDefault(paramString(params[1]));
    if (sAction == "setmaster")
        return extKeySetMaster(paramString(params[1]));
    return extKeySetActive(paramString(params[1]), paramString(params[2]));
}
