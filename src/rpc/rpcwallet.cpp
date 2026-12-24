// SPDX-FileCopyrightText: © 2025 ALIAS Developers
// SPDX-FileCopyrightText: © 2020 Alias Developers
// SPDX-FileCopyrightText: © 2016 SpectreCoin Developers
// SPDX-FileCopyrightText: © 2010 Satoshi Nakamoto
// SPDX-FileCopyrightText: © 2009 Bitcoin Developers
//
// SPDX-License-Identifier: MIT

#include "wallet/wallet.h"
#include "wallet/walletdb.h"
#include "rpc/rpcserver.h"
#include "init/init.h"
#include "base58.h"
#include "wallet/txdb.h"
#include "anon/stealth.h"
#include "anon/ringsig.h"
#include "wallet/coincontrol.h"
#include <algorithm>
#include <sstream>

using namespace json_spirit;

int64_t nWalletUnlockTime;
static CCriticalSection cs_nWalletUnlockTime;

extern void TxToJSON(const CTransaction& tx, const uint256 hashBlock, json_spirit::Object& entry);

static void accountingDeprecationCheck()
{
    if (!GetBoolArg("-enableaccounts", false))
        throw std::runtime_error(
            "Accounting API is deprecated and will be removed in future.\n"
            "It can easily result in negative or odd balances if misused or misunderstood, which has happened in the field.\n"
            "If you still want to enable it, add to your config file enableaccounts=1\n");

    if (GetBoolArg("-staking", true))
        throw std::runtime_error("If you want to use accounting API, staking must be disabled, add to your config file staking=0\n");
}

std::string HelpRequiringPassphrase()
{
    return pwalletMain->IsCrypted()
        ? "\nrequires wallet passphrase to be set with walletpassphrase first"
        : "";
}

void EnsureWalletIsUnlocked()
{
    if (pwalletMain->IsLocked())
        throw JSONRPCError(RPC_WALLET_UNLOCK_NEEDED, "Error: Please enter the wallet passphrase with walletpassphrase first.");
    if (fWalletUnlockStakingOnly)
        throw JSONRPCError(RPC_WALLET_UNLOCK_NEEDED, "Error: Wallet is unlocked for staking only.");
}

void WalletTxToJSON(const CWalletTx& wtx, Object& entry, bool listNarrations=true)
{
    entry.push_back(Pair("version", wtx.nVersion));
    int confirms = wtx.GetDepthInMainChain();
    entry.push_back(Pair("confirmations", confirms));
    if (wtx.IsCoinBase() || wtx.IsCoinStake())
        entry.push_back(Pair("generated", true));

    if (confirms > 0)
    {
        entry.push_back(Pair("blockhash", wtx.hashBlock.GetHex()));
        entry.push_back(Pair("blockindex", wtx.nIndex));

        int64_t nTime = 0;
        if (nNodeMode == NT_FULL)
        {
            nTime = mapBlockIndex[wtx.hashBlock]->nTime;
        } else
        {
            std::map<uint256, CBlockThinIndex*>::iterator mi = mapBlockThinIndex.find(wtx.hashBlock);
            if (mi != mapBlockThinIndex.end())
                nTime = (*mi).second->nTime;
        };

        entry.push_back(Pair("blocktime", nTime));
    };

    entry.push_back(Pair("txid", wtx.GetHash().GetHex()));
    entry.push_back(Pair("time", (int64_t)wtx.GetTxTime()));
    entry.push_back(Pair("timereceived", (int64_t)wtx.nTimeReceived));

    BOOST_FOREACH(const PAIRTYPE(std::string,std::string)& item, wtx.mapValue)
        if (listNarrations || item.first.substr(0,2) != "n_")
            entry.push_back(Pair(item.first, item.second));
}

std::string AccountFromValue(const Value& value)
{
    std::string strAccount = value.get_str();
    if (strAccount == "*")
        throw JSONRPCError(RPC_WALLET_INVALID_ACCOUNT_NAME, "Invalid account name");
    return strAccount;
}

Value getinfo(const Array& params, bool fHelp)
{
    static const char *help = ""
        "getinfo ['env']\n"
        "Returns an object containing various state info.";

    if (fHelp || params.size() > 1)
        throw std::runtime_error(help);

    proxyType proxy;
    GetProxy(NET_IPV4, proxy);

    Object obj, diff;

    if (params.size() > 0)
    {
        if (params[0].get_str().compare("env") == 0)
        {
            obj.push_back(Pair("version",           FormatFullVersion()));
            obj.push_back(Pair("mode",              std::string(GetNodeModeName(nNodeMode))));
            obj.push_back(Pair("state",             nNodeMode == NT_THIN ? std::string(GetNodeStateName(nNodeState)) : "Full Node"));

            obj.push_back(Pair("protocolversion",   (int)PROTOCOL_VERSION));

            obj.push_back(Pair("testnet",           fTestNet));

            obj.push_back(Pair("debug",             fDebug));
            obj.push_back(Pair("debugpos",          fDebugPoS));
            obj.push_back(Pair("debugringsig",      fDebugRingSig));

            obj.push_back(Pair("datadir",           GetDataDir().string()));

            obj.push_back(Pair("walletfile",        pwalletMain->strWalletFile));
            obj.push_back(Pair("walletversion",     pwalletMain->GetVersion()));
            obj.push_back(Pair("walletcrypted",     pwalletMain->IsCrypted()));
            obj.push_back(Pair("walletlocked",      pwalletMain->IsCrypted() ?  pwalletMain->IsLocked() ? "Locked" : "Unlocked" : "Uncrypted"));
            obj.push_back(Pair("walletunlockedto",  pwalletMain->IsCrypted() ? !pwalletMain->IsLocked() ? strprintf("%d", (int64_t)nWalletUnlockTime / 1000).c_str() : "Locked" : "Uncrypted"));

            obj.push_back(Pair("errors",        GetWarnings("statusbar")));

            return obj;
        } else
        {
            throw std::runtime_error(help);
        };
    };

    obj.push_back(Pair("version",       FormatFullVersion()));
    obj.push_back(Pair("mode",          std::string(GetNodeModeName(nNodeMode))));
    obj.push_back(Pair("state",         nNodeMode == NT_THIN ? std::string(GetNodeStateName(nNodeState)) : "Full Node"));

    obj.push_back(Pair("protocolversion",          (int)PROTOCOL_VERSION));
    obj.push_back(Pair("walletversion",            pwalletMain->GetVersion()));
    int64_t balancePublic = pwalletMain->GetBalance(), balancePrivate = pwalletMain->GetSpectreBalance();
    obj.push_back(Pair("balance",                  ValueFromAmount(balancePublic + balancePrivate)));
    obj.push_back(Pair("balance_public",           ValueFromAmount(balancePublic)));
    obj.push_back(Pair("balance_private",          ValueFromAmount(balancePrivate)));
    obj.push_back(Pair("newmint",                  ValueFromAmount(pwalletMain->GetNewMint())));
    int64_t stakePublic = pwalletMain->GetStake(), stakePrivate = pwalletMain->GetSpectreStake();
    obj.push_back(Pair("stake",                    ValueFromAmount(stakePublic + stakePrivate)));
    obj.push_back(Pair("stake_public",             ValueFromAmount(stakePublic)));
    obj.push_back(Pair("stake_private",            ValueFromAmount(stakePrivate)));
    int64_t unconfirmedBalPublic = pwalletMain->GetUnconfirmedBalance(), unconfirmedBalPrivate = pwalletMain->GetUnconfirmedSpectreBalance();
    obj.push_back(Pair("unconfirmedbalance",       ValueFromAmount(unconfirmedBalPublic + unconfirmedBalPrivate)));
    obj.push_back(Pair("unconfirmedbalance_public", ValueFromAmount(unconfirmedBalPublic)));
    obj.push_back(Pair("unconfirmedbalance_private",ValueFromAmount(unconfirmedBalPrivate)));
    int64_t stakeweightPublic = pwalletMain->GetStakeWeight(), stakeweightPrivate = pwalletMain->GetSpectreStakeWeight();
    obj.push_back(Pair("stakeweight",              ValueFromAmount(stakeweightPublic + stakeweightPrivate)));
    obj.push_back(Pair("stakeweight_public",       ValueFromAmount(stakeweightPublic)));
    obj.push_back(Pair("stakeweight_private",      ValueFromAmount(stakeweightPrivate)));
    obj.push_back(Pair("reserve",                  ValueFromAmount(nReserveBalance)));

    obj.push_back(Pair("blocks",        (int)nBestHeight));
    if (nNodeMode == NT_THIN)
        obj.push_back(Pair("filteredblocks",   (int)nHeightFilteredNeeded));

    obj.push_back(Pair("timeoffset",    (int64_t)GetTimeOffset()));

    if (nNodeMode == NT_FULL)
    {
        int64_t moneysupply_total = pindexBest->nMoneySupply, moneysupply_private = pindexBest->nAnonSupply;
        obj.push_back(Pair("moneysupply",  ValueFromAmount(moneysupply_total)));
        obj.push_back(Pair("moneysupply_public",   ValueFromAmount(moneysupply_total - moneysupply_private)));
        obj.push_back(Pair("moneysupply_private",   ValueFromAmount(moneysupply_private)));
    }

    obj.push_back(Pair("connections",   (int)vNodes.size()));
    obj.push_back(Pair("datareceived",  bytesReadable(CNode::GetTotalBytesRecv())));
    obj.push_back(Pair("datasent",      bytesReadable(CNode::GetTotalBytesSent())));


    obj.push_back(Pair("proxy",         (proxy.IsValid() ? proxy.ToStringIPPort() : std::string())));
    obj.push_back(Pair("ip",            addrSeenByPeer.ToStringIP()));


    if (nNodeMode == NT_FULL)
    {
        diff.push_back(Pair("proof-of-work",  GetDifficulty()));
        diff.push_back(Pair("proof-of-stake", GetDifficulty(GetLastBlockIndex(pindexBest, true))));
    } else
    {
        diff.push_back(Pair("proof-of-work",  GetHeaderDifficulty()));
        diff.push_back(Pair("proof-of-stake", GetHeaderDifficulty(GetLastBlockThinIndex(pindexBestHeader, true))));
    };

    obj.push_back(Pair("difficulty",    diff));
    obj.push_back(Pair("testnet",       fTestNet));
    obj.push_back(Pair("keypoolsize",   (int)pwalletMain->GetKeyPoolSize()));
    obj.push_back(Pair("paytxfee",      ValueFromAmount(nTransactionFee)));
    obj.push_back(Pair("mininput",      ValueFromAmount(nMinimumInputValue)));
    if (pwalletMain->IsCrypted())
        obj.push_back(Pair("unlocked_until", (int64_t)nWalletUnlockTime / 1000));
    obj.push_back(Pair("errors",        GetWarnings("statusbar")));
    return obj;
}


Value getnewpubkey(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 1)
        throw std::runtime_error(
            "getnewpubkey [account]\n"
            "Returns new public key for coinbase generation.");

    // Parse the account first so we don't generate a key if there's an error
    std::string strAccount;
    if (params.size() > 0)
    {
        strAccount = AccountFromValue(params[0]);
    };

    if (pwalletMain->IsLocked())
        throw std::runtime_error("Wallet is locked.");

    // Generate a new key that is added to wallet

    CPubKey newKey;
    if (0 != pwalletMain->NewKeyFromAccount(newKey))
        throw std::runtime_error("NewKeyFromAccount failed.");
    CKeyID keyID = newKey.GetID();

    pwalletMain->SetAddressBookName(keyID, strAccount, NULL, true, true);

    return HexStr(newKey.begin(), newKey.end());
}


Value getnewaddress(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 1)
        throw std::runtime_error(
            "getnewaddress [account]\n"
            "Returns a new ALIAS address for receiving payments.  "
            "If [account] is specified, it is added to the address book "
            "so payments received with the address will be credited to [account].");

    // Parse the account first so we don't generate a key if there's an error
    std::string strAccount;
    if (params.size() > 0)
        strAccount = AccountFromValue(params[0]);


    // Generate a new key that is added to wallet
    CPubKey newKey;
    if (0 != pwalletMain->NewKeyFromAccount(newKey))
        throw std::runtime_error("NewKeyFromAccount failed.");
    CKeyID keyID = newKey.GetID();

    pwalletMain->SetAddressBookName(keyID, strAccount, NULL, true, true);

    return CBitcoinAddress(keyID).ToString();
}

Value getnewextaddress(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 1)
        throw std::runtime_error(
            "getnewextaddress [label]\n"
            "Returns a new ALIAS ext address for receiving payments."
            "If [label] is specified, it is added to the address book. ");

    std::string strLabel;
    if (params.size() > 0)
        strLabel = params[0].get_str();


    // Generate a new key that is added to wallet
    CStoredExtKey *sek = new CStoredExtKey();
    if (0 != pwalletMain->NewExtKeyFromAccount(strLabel, sek))
    {
        delete sek;
        throw std::runtime_error("NewExtKeyFromAccount failed.");
    };
    pwalletMain->SetAddressBookName(sek->kp, strLabel, NULL, true, true);

    // - CBitcoinAddress displays public key only
    return CBitcoinAddress(sek->kp).ToString();
}




CBitcoinAddress GetAccountAddress(std::string strAccount, bool bForceNew=false)
{
    CWalletDB walletdb(pwalletMain->strWalletFile);

    CAccount account;
    walletdb.ReadAccount(strAccount, account);

    bool bKeyUsed = false;

    // Check if the current key has been used
    if (account.vchPubKey.IsValid())
    {
        CScript scriptPubKey;
        scriptPubKey.SetDestination(account.vchPubKey.GetID());
        for (std::map<uint256, CWalletTx>::iterator it = pwalletMain->mapWallet.begin();
             it != pwalletMain->mapWallet.end() && account.vchPubKey.IsValid();
             ++it)
        {
            const CWalletTx& wtx = (*it).second;
            BOOST_FOREACH(const CTxOut& txout, wtx.vout)
                if (txout.scriptPubKey == scriptPubKey)
                    bKeyUsed = true;
        }
    }

    // Generate a new key
    if (!account.vchPubKey.IsValid() || bForceNew || bKeyUsed)
    {
        // Generate a new key that is added to wallet
        CPubKey newKey;

        if (0 != pwalletMain->NewKeyFromAccount(newKey))
            throw std::runtime_error("NewKeyFromAccount failed.");
        account.vchPubKey = newKey;

        pwalletMain->SetAddressBookName(account.vchPubKey.GetID(), strAccount);
        walletdb.WriteAccount(strAccount, account);
    }

    return CBitcoinAddress(account.vchPubKey.GetID());
}

Value getaccountaddress(const Array& params, bool fHelp)
{
    if (fHelp || params.size() != 1)
        throw std::runtime_error(
            "getaccountaddress <account>\n"
            "Returns the current ALIAS address for receiving payments to this account.");

    // Parse the account first so we don't generate a key if there's an error
    std::string strAccount = AccountFromValue(params[0]);

    Value ret;

    ret = GetAccountAddress(strAccount).ToString();

    return ret;
}



Value setaccount(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 1 || params.size() > 2)
        throw std::runtime_error(
            "setaccount <public_address> <account>\n"
            "Sets the account associated with the given address.");

    CBitcoinAddress address(params[0].get_str());
    if (!address.IsValid())
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid ALIAS address");


    std::string strAccount;
    if (params.size() > 1)
        strAccount = AccountFromValue(params[1]);

    // Detect when changing the account of an address that is the 'unused current key' of another account:
    if (pwalletMain->mapAddressBook.count(address.Get()))
    {
        std::string strOldAccount = pwalletMain->mapAddressBook[address.Get()];
        if (address == GetAccountAddress(strOldAccount))
            GetAccountAddress(strOldAccount, true);
    };

    pwalletMain->SetAddressBookName(address.Get(), strAccount);

    return Value::null;
}


Value getaccount(const Array& params, bool fHelp)
{
    if (fHelp || params.size() != 1)
        throw std::runtime_error(
            "getaccount <public_address>\n"
            "Returns the account associated with the given address.");

    CBitcoinAddress address(params[0].get_str());
    if (!address.IsValid())
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid ALIAS address");

    std::string strAccount;
    std::map<CTxDestination, std::string>::iterator mi = pwalletMain->mapAddressBook.find(address.Get());
    if (mi != pwalletMain->mapAddressBook.end() && !(*mi).second.empty())
        strAccount = (*mi).second;
    return strAccount;
}


Value getaddressesbyaccount(const Array& params, bool fHelp)
{
    if (fHelp || params.size() != 1)
        throw std::runtime_error(
            "getaddressesbyaccount <account>\n"
            "Returns the list of addresses for the given account.");

    std::string strAccount = AccountFromValue(params[0]);

    // Find all addresses that have the given account
    Array ret;
    BOOST_FOREACH(const PAIRTYPE(CBitcoinAddress, std::string)& item, pwalletMain->mapAddressBook)
    {
        const CBitcoinAddress& address = item.first;
        const std::string& strName = item.second;
        if (strName == strAccount)
            ret.push_back(address.ToString());
    }
    return ret;
}

Value sendtoaddress(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 2 || params.size() > 5)
        throw std::runtime_error(
            "sendtoaddress <public_address> <amount> [comment] [comment-to] [narration]\n" // Exchanges use the comments internally...
            "sendtoaddress <public_address> <amount> [narration]\n"
            "<amount> is a real and is rounded to the nearest 0.000001"
            + HelpRequiringPassphrase());

    EnsureWalletIsUnlocked();

    if (params[0].get_str().length() > 75
        && IsStealthAddress(params[0].get_str()))
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Only private ALIAS can be send to a private address, use sendprivate instead");

    std::string sAddrIn = params[0].get_str();
    CBitcoinAddress address(sAddrIn);
    if (!address.IsValid())
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid ALIAS address");

    // Amount
    int64_t nAmount = AmountFromValue(params[1]);

    CWalletTx wtx;
    std::string sNarr;

    // Wallet comments
    if (params.size() > 2 && params[2].type() != null_type && !params[2].get_str().empty())
        wtx.mapValue["comment"] = params[2].get_str();
    if (params.size() > 3 && params[3].type() != null_type && !params[3].get_str().empty())
        wtx.mapValue["to"]      = params[3].get_str();
    if (params.size() > 4 && params[4].type() != null_type && !params[4].get_str().empty())
        sNarr                   = params[4].get_str();
    if (sNarr.length() > 24)
        throw std::runtime_error("Narration must be 24 characters or less.");

    std::string strError = pwalletMain->SendMoneyToDestination(address.Get(), nAmount, sNarr, wtx);

    if (strError != "")
        throw JSONRPCError(RPC_WALLET_ERROR, strError);

    return wtx.GetHash().GetHex();
}

Value listaddressgroupings(const Array& params, bool fHelp)
{
    if (fHelp)
        throw std::runtime_error(
            "listaddressgroupings\n"
            "Lists groups of addresses which have had their common ownership\n"
            "made public by common use as inputs or as the resulting change\n"
            "in past transactions");

    Array jsonGroupings;
    std::map<CTxDestination, int64_t> balances = pwalletMain->GetAddressBalances();
    BOOST_FOREACH(std::set<CTxDestination> grouping, pwalletMain->GetAddressGroupings())
    {
        Array jsonGrouping;
        BOOST_FOREACH(CTxDestination address, grouping)
        {
            Array addressInfo;
            addressInfo.push_back(CBitcoinAddress(address).ToString());
            addressInfo.push_back(ValueFromAmount(balances[address]));
            {
                LOCK(pwalletMain->cs_wallet);
                if (pwalletMain->mapAddressBook.find(CBitcoinAddress(address).Get()) != pwalletMain->mapAddressBook.end())
                    addressInfo.push_back(pwalletMain->mapAddressBook.find(CBitcoinAddress(address).Get())->second);
            } // cs_wallet
            jsonGrouping.push_back(addressInfo);
        };
        jsonGroupings.push_back(jsonGrouping);
    };
    return jsonGroupings;
}

Value signmessage(const Array& params, bool fHelp)
{
    if (fHelp || params.size() != 2)
        throw std::runtime_error(
            "signmessage <public_address> <message>\n"
            "Sign a message with the private key of an address");

    EnsureWalletIsUnlocked();

    std::string strAddress = params[0].get_str();
    std::string strMessage = params[1].get_str();

    CBitcoinAddress addr(strAddress);
    if (!addr.IsValid())
        throw JSONRPCError(RPC_TYPE_ERROR, "Invalid address");

    CKeyID keyID;
    if (!addr.GetKeyID(keyID))
        throw JSONRPCError(RPC_TYPE_ERROR, "Address does not refer to key");

    CKey key;
    if (!pwalletMain->GetKey(keyID, key))
        throw JSONRPCError(RPC_WALLET_ERROR, "Private key not available");

    CDataStream ss(SER_GETHASH, 0);
    ss << strMessageMagic;
    ss << strMessage;

    std::vector<unsigned char> vchSig;
    if (!key.SignCompact(Hash(ss.begin(), ss.end()), vchSig))
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Sign failed");

    return EncodeBase64(&vchSig[0], vchSig.size());
}

Value verifymessage(const Array& params, bool fHelp)
{
    if (fHelp || params.size() != 3)
        throw std::runtime_error(
            "verifymessage <public_address> <signature> <message>\n"
            "Verify a signed message");

    std::string strAddress  = params[0].get_str();
    std::string strSign     = params[1].get_str();
    std::string strMessage  = params[2].get_str();

    CBitcoinAddress addr(strAddress);
    if (!addr.IsValid())
        throw JSONRPCError(RPC_TYPE_ERROR, "Invalid address");

    CKeyID keyID;
    if (!addr.GetKeyID(keyID))
        throw JSONRPCError(RPC_TYPE_ERROR, "Address does not refer to key");

    bool fInvalid = false;
    std::vector<unsigned char> vchSig = DecodeBase64(strSign.c_str(), &fInvalid);

    if (fInvalid)
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Malformed base64 encoding");

    CHashWriter ss(SER_GETHASH, 0);
    ss << strMessageMagic;
    ss << strMessage;

    CPubKey pubkey;
    if (!pubkey.RecoverCompact(ss.GetHash(), vchSig))
        return false;

    return (pubkey.GetID() == keyID);
}


Value getreceivedbyaddress(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 1 || params.size() > 2)
        throw std::runtime_error(
            "getreceivedbyaddress <public_address> [minconf=1]\n"
            "Returns the total amount received by <public_address> in transactions with at least [minconf] confirmations.");

    // Bitcoin address
    CBitcoinAddress address = CBitcoinAddress(params[0].get_str());
    CScript scriptPubKey;
    if (!address.IsValid())
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid ALIAS address");
    scriptPubKey.SetDestination(address.Get());
    if (!IsMine(*pwalletMain,scriptPubKey))
        return (double)0.0;

    // Minimum confirmations
    int nMinDepth = 1;
    if (params.size() > 1)
        nMinDepth = params[1].get_int();

    // Tally
    int64_t nAmount = 0;
    for (std::map<uint256, CWalletTx>::iterator it = pwalletMain->mapWallet.begin(); it != pwalletMain->mapWallet.end(); ++it)
    {
        const CWalletTx& wtx = (*it).second;
        if (wtx.IsCoinBase() || wtx.IsCoinStake() || !wtx.IsFinal())
            continue;

        BOOST_FOREACH(const CTxOut& txout, wtx.vout)
            if (txout.scriptPubKey == scriptPubKey)
                if (wtx.GetDepthInMainChain() >= nMinDepth)
                    nAmount += txout.nValue;
    }

    return  ValueFromAmount(nAmount);
}


void GetAccountAddresses(std::string strAccount, std::set<CTxDestination>& setAddress)
{
    BOOST_FOREACH(const PAIRTYPE(CTxDestination, std::string)& item, pwalletMain->mapAddressBook)
    {
        const CTxDestination& address = item.first;
        const std::string& strName = item.second;
        if (strName == strAccount)
            setAddress.insert(address);
    };
}

Value getreceivedbyaccount(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 1 || params.size() > 2)
        throw std::runtime_error(
            "getreceivedbyaccount <account> [minconf=1]\n"
            "Returns the total amount received by addresses with <account> in transactions with at least [minconf] confirmations.");

    accountingDeprecationCheck();

    // Minimum confirmations
    int nMinDepth = 1;
    if (params.size() > 1)
        nMinDepth = params[1].get_int();

    // Get the set of pub keys assigned to account
    std::string strAccount = AccountFromValue(params[0]);
    std::set<CTxDestination> setAddress;
    GetAccountAddresses(strAccount, setAddress);

    // Tally
    int64_t nAmount = 0;
    for (std::map<uint256, CWalletTx>::iterator it = pwalletMain->mapWallet.begin(); it != pwalletMain->mapWallet.end(); ++it)
    {
        const CWalletTx& wtx = (*it).second;
        if (wtx.IsCoinBase() || wtx.IsCoinStake() || !wtx.IsFinal())
            continue;

        BOOST_FOREACH(const CTxOut& txout, wtx.vout)
        {
            CTxDestination address;
            if (ExtractDestination(txout.scriptPubKey, address) && IsDestMine(*pwalletMain, address) && setAddress.count(address))
                if (wtx.GetDepthInMainChain() >= nMinDepth)
                    nAmount += txout.nValue;
        };
    };

    return (double)nAmount / (double)COIN;
}


int64_t GetAccountBalance(CWalletDB& walletdb, const std::string& strAccount, int nMinDepth)
{
    int64_t nBalance = 0;

    // Tally wallet transactions
    for (std::map<uint256, CWalletTx>::iterator it = pwalletMain->mapWallet.begin(); it != pwalletMain->mapWallet.end(); ++it)
    {
        const CWalletTx& wtx = (*it).second;
        if (!wtx.IsFinal() || wtx.GetDepthInMainChain() < 0)
            continue;

        int64_t nReceived, nSent, nFee;
        wtx.GetAccountAmounts(strAccount, nReceived, nSent, nFee);

        if (nReceived != 0 && wtx.GetDepthInMainChain() >= nMinDepth && wtx.GetBlocksToMaturity() == 0)
            nBalance += nReceived;
        nBalance -= nSent + nFee;
    }

    // Tally internal accounting entries
    nBalance += walletdb.GetAccountCreditDebit(strAccount);

    return nBalance;
}

int64_t GetAccountBalance(const std::string& strAccount, int nMinDepth)
{
    CWalletDB walletdb(pwalletMain->strWalletFile);
    return GetAccountBalance(walletdb, strAccount, nMinDepth);
}


Value getbalance(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 2)
        throw std::runtime_error(
            "getbalance [account] [minconf=1]\n"
            "If [account] is not specified, returns the server's total available balance.\n"
            "If [account] is specified, returns the balance in the account.");

    if (params.size() == 0)
        return  ValueFromAmount(pwalletMain->GetBalance());

    int nMinDepth = 1;
    if (params.size() > 1)
        nMinDepth = params[1].get_int();

    if (params[0].get_str() == "*")
    {
        // Calculate total balance a different way from GetBalance()
        // (GetBalance() sums up all unspent TxOuts)
        // getbalance and getbalance '*' 0 should return the same number.
        int64_t nBalance = 0;
        for (std::map<uint256, CWalletTx>::iterator it = pwalletMain->mapWallet.begin(); it != pwalletMain->mapWallet.end(); ++it)
        {
            const CWalletTx& wtx = (*it).second;
            if (!wtx.IsTrusted())
                continue;

            int64_t allFee;
            std::string strSentAccount;
            std::list<CTxDestinationDetail> listReceived;
            std::list<CTxDestinationDetail> listSent;
            wtx.GetDestinationDetails(listReceived, listSent, allFee, strSentAccount);
            if (wtx.GetDepthInMainChain() >= nMinDepth && wtx.GetBlocksToMaturity() == 0)
            {
                for(const auto & destination : listReceived)
                    nBalance += destination.amount;
            };
            for(const auto & destination : listSent)
                nBalance -= destination.amount;
            nBalance -= allFee;
        };
        return  ValueFromAmount(nBalance);
    };

    accountingDeprecationCheck();

    std::string strAccount = AccountFromValue(params[0]);

    int64_t nBalance = GetAccountBalance(strAccount, nMinDepth);

    return ValueFromAmount(nBalance);
}


Value movecmd(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 3 || params.size() > 5)
        throw std::runtime_error(
            "move <fromaccount> <toaccount> <amount> [minconf=1] [comment]\n"
            "Move from one account in your wallet to another.");

    accountingDeprecationCheck();

    std::string strFrom = AccountFromValue(params[0]);
    std::string strTo = AccountFromValue(params[1]);
    int64_t nAmount = AmountFromValue(params[2]);

    if (params.size() > 3)
        // unused parameter, used to be nMinDepth, keep type-checking it though
        (void)params[3].get_int();
    std::string strComment;
    if (params.size() > 4)
        strComment = params[4].get_str();

    CWalletDB walletdb(pwalletMain->strWalletFile);
    if (!walletdb.TxnBegin())
        throw JSONRPCError(RPC_DATABASE_ERROR, "database error");

    int64_t nNow = GetAdjustedTime();

    // Debit
    CAccountingEntry debit;
    debit.nOrderPos = pwalletMain->IncOrderPosNext(&walletdb);
    debit.strAccount = strFrom;
    debit.nCreditDebit = -nAmount;
    debit.nTime = nNow;
    debit.strOtherAccount = strTo;
    debit.strComment = strComment;
    walletdb.WriteAccountingEntry(debit);

    // Credit
    CAccountingEntry credit;
    credit.nOrderPos = pwalletMain->IncOrderPosNext(&walletdb);
    credit.strAccount = strTo;
    credit.nCreditDebit = nAmount;
    credit.nTime = nNow;
    credit.strOtherAccount = strFrom;
    credit.strComment = strComment;
    walletdb.WriteAccountingEntry(credit);

    if (!walletdb.TxnCommit())
        throw JSONRPCError(RPC_DATABASE_ERROR, "database error");

    return true;
}


Value sendfrom(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 3 || params.size() > 7)
        throw std::runtime_error(
            "sendfrom <fromaccount> <topublicaddress> <amount> [minconf=1] [comment] [comment-to] [narration] \n"
            "<amount> is a real and is rounded to the nearest 0.000001"
            + HelpRequiringPassphrase());

    EnsureWalletIsUnlocked();

    std::string strAccount = AccountFromValue(params[0]);
    CBitcoinAddress address(params[1].get_str());
    if (!address.IsValid())
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid ALIAS address");
    int64_t nAmount = AmountFromValue(params[2]);

    int nMinDepth = 1;
    if (params.size() > 3)
        nMinDepth = params[3].get_int();

    CWalletTx wtx;
    wtx.strFromAccount = strAccount;

    if (params.size() > 4 && params[4].type() != null_type && !params[4].get_str().empty())
        wtx.mapValue["comment"] = params[4].get_str();
    if (params.size() > 5 && params[5].type() != null_type && !params[5].get_str().empty())
        wtx.mapValue["to"]      = params[5].get_str();

    std::string sNarr;
    if (params.size() > 6 && params[6].type() != null_type && !params[6].get_str().empty())
        sNarr = params[6].get_str();

    if (sNarr.length() > 24)
        throw std::runtime_error("Narration must be 24 characters or less.");

    // Check funds
    int64_t nBalance = GetAccountBalance(strAccount, nMinDepth);
    if (nAmount > nBalance)
        throw JSONRPCError(RPC_WALLET_INSUFFICIENT_FUNDS, "Account has insufficient funds");

    // Send
    std::string strError = pwalletMain->SendMoneyToDestination(address.Get(), nAmount, sNarr, wtx);
    if (strError != "")
        throw JSONRPCError(RPC_WALLET_ERROR, strError);

    return wtx.GetHash().GetHex();
}


Value sendmany(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 2 || params.size() > 4)
        throw std::runtime_error(
            "sendmany <fromaccount> {public_address:amount,...} [minconf=1] [comment]\n"
            "amounts are double-precision floating point numbers"
            + HelpRequiringPassphrase());

    std::string strAccount = AccountFromValue(params[0]);
    Object sendTo = params[1].get_obj();
    int nMinDepth = 1;
    if (params.size() > 2)
        nMinDepth = params[2].get_int();

    CWalletTx wtx;
    wtx.strFromAccount = strAccount;
    if (params.size() > 3 && params[3].type() != null_type && !params[3].get_str().empty())
        wtx.mapValue["comment"] = params[3].get_str();

    std::set<CBitcoinAddress> setAddress;
    std::vector<std::pair<CScript, int64_t> > vecSend;

    int64_t totalAmount = 0;
    BOOST_FOREACH(const Pair& s, sendTo)
    {
        CBitcoinAddress address(s.name_);
        if (!address.IsValid())
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, std::string("Invalid ALIAS address: ")+s.name_);

        if (setAddress.count(address))
            throw JSONRPCError(RPC_INVALID_PARAMETER, std::string("Invalid parameter, duplicated address: ")+s.name_);
        setAddress.insert(address);

        CScript scriptPubKey;
        scriptPubKey.SetDestination(address.Get());
        int64_t nAmount = AmountFromValue(s.value_);

        totalAmount += nAmount;

        vecSend.push_back(make_pair(scriptPubKey, nAmount));
    };

    EnsureWalletIsUnlocked();

    // Check funds
    int64_t nBalance = GetAccountBalance(strAccount, nMinDepth);
    if (totalAmount > nBalance)
        throw JSONRPCError(RPC_WALLET_INSUFFICIENT_FUNDS, "Account has insufficient funds");

    // Send
    int64_t nFeeRequired = 0;
    int nChangePos;
    bool fCreated = pwalletMain->CreateTransaction(vecSend, wtx, nFeeRequired, nChangePos);
    if (!fCreated)
    {
        if (totalAmount + nFeeRequired > pwalletMain->GetBalance())
            throw JSONRPCError(RPC_WALLET_INSUFFICIENT_FUNDS, "Insufficient funds");
        throw JSONRPCError(RPC_WALLET_ERROR, "Transaction creation failed");
    }
    if (!pwalletMain->CommitTransaction(wtx))
        throw JSONRPCError(RPC_WALLET_ERROR, "Transaction commit failed");

    return wtx.GetHash().GetHex();
}


/**
 * Used by addmultisigaddress / createmultisig:
 */
CScript _createmultisig_redeemScript(const Array& params)
{
    int nRequired = params[0].get_int();
    const Array& keys = params[1].get_array();

    // Gather public keys
    if (nRequired < 1)
        throw std::runtime_error("a multisignature address must require at least one key to redeem");
    if ((int)keys.size() < nRequired)
        throw std::runtime_error(
            strprintf("not enough keys supplied "
                      "(got %u keys, but need at least %d to redeem)", keys.size(), nRequired));
    if (keys.size() > 16)
        throw std::runtime_error("Number of addresses involved in the multisignature address creation > 16\nReduce the number");
    std::vector<CPubKey> pubkeys;
    pubkeys.resize(keys.size());
    for (unsigned int i = 0; i < keys.size(); i++)
    {
        const std::string& ks = keys[i].get_str();
        // Case 1: Bitcoin address and we have full public key:
        CBitcoinAddress address(ks);
        if (pwalletMain && address.IsValid())
        {
            CKeyID keyID;
            if (!address.GetKeyID(keyID))
                throw std::runtime_error(
                    strprintf("%s does not refer to a key",ks));
            CPubKey vchPubKey;
            if (!pwalletMain->GetPubKey(keyID, vchPubKey))
                throw std::runtime_error(
                    strprintf("no full public key for address %s",ks));
            if (!vchPubKey.IsFullyValid())
                throw std::runtime_error(" Invalid public key: "+ks);
            pubkeys[i] = vchPubKey;
        }
        // Case 2: hex public key
        else
        if (IsHex(ks))
        {
            CPubKey vchPubKey(ParseHex(ks));
            if (!vchPubKey.IsFullyValid())
                throw std::runtime_error(" Invalid public key: "+ks);
            pubkeys[i] = vchPubKey;
        }
        else
        {
            throw std::runtime_error(" Invalid public key: "+ks);
        }
    }
    CScript result = GetScriptForMultisig(nRequired, pubkeys);

    if (result.size() > MAX_SCRIPT_ELEMENT_SIZE)
        throw std::runtime_error(
                strprintf("redeemScript exceeds size limit: %d > %d", result.size(), MAX_SCRIPT_ELEMENT_SIZE));

    return result;
}

Value addmultisigaddress(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 2 || params.size() > 3)
    {
        std::string msg = "addmultisigaddress <nrequired> <'[\"key\",\"key\"]'> [account]\n"
            "Add a nrequired-to-sign multisignature address to the wallet\"\n"
            "each key is a ALIAS address or hex-encoded public key\n"
            "If [account] is specified, assign address to [account].";
        throw std::runtime_error(msg);
    };

    std::string strAccount;
    if (params.size() > 2)
        strAccount = AccountFromValue(params[2]);


    // Construct using pay-to-script-hash:
    CScript inner = _createmultisig_redeemScript(params);
    CScriptID innerID(inner);
    CBitcoinAddress address(innerID);

    if (!pwalletMain->AddCScript(inner))
        throw std::runtime_error("AddCScript() failed");

    pwalletMain->SetAddressBookName(innerID, strAccount);
    return CBitcoinAddress(innerID).ToString();
}

Value createmultisig(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 2 || params.size() > 3)
    {
        std::string msg = "addmultisigaddress <nrequired> <'[\"key\",\"key\"]'> [account]\n"
            "\nCreates a multi-signature address with n signature of m keys required.\n"
            "Returns a json object with the address and redeemScript.\n"
            "Each key is a ALIAS address or hex-encoded public key.\n"
            "\nArguments:\n"
            "1. nrequired      (numeric, required) The number of required signatures out of the n keys or addresses.\n"
            "2. \"keys\"       (string, required) A json array of keys which are bitcoin addresses or hex-encoded public keys\n"
            "     [\n"
            "       \"key\"    (string) bitcoin address or hex-encoded public key\n"
            "       ,...\n"
            "     ]\n"
            "\nResult:\n"
            "{\n"
            "  \"address\":\"multisigaddress\",  (string) The value of the new multisig address.\n"
            "  \"redeemScript\":\"script\"       (string) The string value of the hex-encoded redemption script.\n"
            "}\n"
            ;
        throw std::runtime_error(msg);
    };

    // Construct using pay-to-script-hash:
    CScript inner = _createmultisig_redeemScript(params);
    CScriptID innerID(inner);
    CBitcoinAddress address(innerID);

    Object result;
    result.push_back(Pair("address", address.ToString()));
    result.push_back(Pair("redeemScript", HexStr(inner.begin(), inner.end())));

    return result;
}

Value addredeemscript(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 1 || params.size() > 2)
    {
        std::string msg = "addredeemscript <redeemScript> [account]\n"
            "Add a P2SH address with a specified redeemScript to the wallet.\n"
            "If [account] is specified, assign address to [account].";
        throw std::runtime_error(msg);
    };

    std::string strAccount;
    if (params.size() > 1)
        strAccount = AccountFromValue(params[1]);

    // Construct using pay-to-script-hash:
    std::vector<unsigned char> innerData = ParseHexV(params[0], "redeemScript");
    CScript inner(innerData.begin(), innerData.end());
    CScriptID innerID = inner.GetID();
    if (!pwalletMain->AddCScript(inner))
        throw std::runtime_error("AddCScript() failed");

    pwalletMain->SetAddressBookName(innerID, strAccount);
    return CBitcoinAddress(innerID).ToString();
}

struct tallyitem
{
    int64_t nAmount;
    int nConf;
    tallyitem()
    {
        nAmount = 0;
        nConf = std::numeric_limits<int>::max();
    }
};

Value ListReceived(const Array& params, bool fByAccounts)
{
    // Minimum confirmations
    int nMinDepth = 1;
    if (params.size() > 0)
        nMinDepth = params[0].get_int();

    // Whether to include empty accounts
    bool fIncludeEmpty = false;
    if (params.size() > 1)
        fIncludeEmpty = params[1].get_bool();

    // Tally
    std::map<CBitcoinAddress, tallyitem> mapTally;
    for (std::map<uint256, CWalletTx>::iterator it = pwalletMain->mapWallet.begin(); it != pwalletMain->mapWallet.end(); ++it)
    {
        const CWalletTx& wtx = (*it).second;

        if (wtx.IsCoinBase() || wtx.IsCoinStake() || !wtx.IsFinal())
            continue;

        int nDepth = wtx.GetDepthInMainChain();
        if (nDepth < nMinDepth)
            continue;

        BOOST_FOREACH(const CTxOut& txout, wtx.vout)
        {
            CTxDestination address;
            if (!ExtractDestination(txout.scriptPubKey, address) || !IsDestMine(*pwalletMain, address))
                continue;

            tallyitem& item = mapTally[address];
            item.nAmount += txout.nValue;
            item.nConf = std::min(item.nConf, nDepth);
        }
    }

    // Reply
    Array ret;
    std::map<std::string, tallyitem> mapAccountTally;
    BOOST_FOREACH(const PAIRTYPE(CBitcoinAddress, std::string)& item, pwalletMain->mapAddressBook)
    {
        const CBitcoinAddress& address = item.first;
        const std::string& strAccount = item.second;
        std::map<CBitcoinAddress, tallyitem>::iterator it = mapTally.find(address);
        if (it == mapTally.end() && !fIncludeEmpty)
            continue;

        int64_t nAmount = 0;
        int nConf = std::numeric_limits<int>::max();
        if (it != mapTally.end())
        {
            nAmount = (*it).second.nAmount;
            nConf = (*it).second.nConf;
        }

        if (fByAccounts)
        {
            tallyitem& item = mapAccountTally[strAccount];
            item.nAmount += nAmount;
            item.nConf = std::min(item.nConf, nConf);
        } else
        {
            Object obj;
            obj.push_back(Pair("address",       address.ToString()));
            obj.push_back(Pair("account",       strAccount));
            obj.push_back(Pair("amount",        ValueFromAmount(nAmount)));
            obj.push_back(Pair("confirmations", (nConf == std::numeric_limits<int>::max() ? 0 : nConf)));
            ret.push_back(obj);
        };
    };

    if (fByAccounts)
    {
        for (std::map<std::string, tallyitem>::iterator it = mapAccountTally.begin(); it != mapAccountTally.end(); ++it)
        {
            int64_t nAmount = (*it).second.nAmount;
            int nConf = (*it).second.nConf;
            Object obj;
            obj.push_back(Pair("account",       (*it).first));
            obj.push_back(Pair("amount",        ValueFromAmount(nAmount)));
            obj.push_back(Pair("confirmations", (nConf == std::numeric_limits<int>::max() ? 0 : nConf)));
            ret.push_back(obj);
        };
    };

    return ret;
}

Value listreceivedbyaddress(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 2)
        throw std::runtime_error(
            "listreceivedbyaddress [minconf=1] [includeempty=false]\n"
            "[minconf] is the minimum number of confirmations before payments are included.\n"
            "[includeempty] whether to include addresses that haven't received any payments.\n"
            "Returns an array of objects containing:\n"
            "  \"address\" : receiving address\n"
            "  \"account\" : the account of the receiving address\n"
            "  \"amount\" : total amount received by the address\n"
            "  \"confirmations\" : number of confirmations of the most recent transaction included");

    return ListReceived(params, false);
}

Value listreceivedbyaccount(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 2)
        throw std::runtime_error(
            "listreceivedbyaccount [minconf=1] [includeempty=false]\n"
            "[minconf] is the minimum number of confirmations before payments are included.\n"
            "[includeempty] whether to include accounts that haven't received any payments.\n"
            "Returns an array of objects containing:\n"
            "  \"account\" : the account of the receiving addresses\n"
            "  \"amount\" : total amount received by addresses with this account\n"
            "  \"confirmations\" : number of confirmations of the most recent transaction included");

    accountingDeprecationCheck();

    return ListReceived(params, true);
}

static void MaybePushAddress(Object & entry, const CTxDestination &dest)
{
    if (dest.type() == typeid(CStealthAddress)) {
        entry.push_back(Pair("address", boost::get<CStealthAddress>(dest).Encoded()));
    }
    else {
        CBitcoinAddress addr;
        if (addr.Set(dest))
            entry.push_back(Pair("address", addr.ToString()));
    }
}

void ListTransactions(const CWalletTx& wtx, const std::string& strAccount, int nMinDepth, bool fLong, Array& ret)
{
    int64_t nFee;
    std::string strSentAccount;
    std::list<CTxDestinationDetail> listReceived;
    std::list<CTxDestinationDetail> listSent;

    wtx.GetDestinationDetails(listReceived, listSent, nFee, strSentAccount);

    bool fAllAccounts = (strAccount == std::string("*"));

    // Sent
    if (!listSent.empty() && wtx.GetBlocksToMaturity() == 0 && (fAllAccounts || strAccount == strSentAccount))
    {
        for(const auto & destination : listSent)
        {
            std::string category = "send";
            if (wtx.IsCoinStake())
            {
                // only add contributions/donations
                std::string strAddress = CBitcoinAddress(destination.address).ToString();
                if (strAddress != Params().GetDevContributionAddress() && strAddress != Params().GetSupplyIncreaseAddress())
                    continue;
                if (wtx.GetDepthAndHeightInMainChain().second % 6 == 0)
                    category = "contributed";
                else
                    category = "donated";
            }
            Object entry;
            entry.push_back(Pair("account", strSentAccount));
            MaybePushAddress(entry, destination.address);
            entry.push_back(Pair("category", category));
            entry.push_back(Pair("amount", ValueFromAmount(-destination.amount)));
            if (destination.vout)
                entry.push_back(Pair("vout", (int)destination.vout.value_or(-1)));
            if (!(wtx.IsCoinBase() || wtx.IsCoinStake()))
                entry.push_back(Pair("fee", ValueFromAmount(-nFee)));
            entry.push_back(Pair("currency", destination.currency == PRIVATE ? "PRIVATE" : "PUBLIC"));
            if (!destination.narration.empty())
                entry.push_back(Pair("narration", destination.narration));
            if (fLong)
                WalletTxToJSON(wtx, entry, false);
            ret.push_back(entry);
        };
    };

    // An orphaned stake is in neither the chain nor the mempool, so its depth
    // is -1, not 0 as in Bitcoin. Count it as 0, or it is never listed and
    // the "orphan" category below is unreachable.
    int nDepth = wtx.GetDepthInMainChain();
    if (nDepth < 0 && (wtx.IsCoinBase() || wtx.IsCoinStake()))
        nDepth = 0;

    // Received
    if (listReceived.size() > 0 && nDepth >= nMinDepth)
    {
        bool stop = false;
        for(const auto & destination : listReceived)
        {

            std::string account;
            if (destination.address.type() == typeid(CStealthAddress))
            {
                CStealthAddress stealthAddress = boost::get<CStealthAddress>(destination.address);
                account = stealthAddress.label;
            }
            else if (pwalletMain->mapAddressBook.count(destination.address))
                account = pwalletMain->mapAddressBook[destination.address];

            if (fAllAccounts || (account == strAccount))
            {
                Object entry;
                entry.push_back(Pair("account", account));
                MaybePushAddress(entry, destination.address);
                if (wtx.IsCoinBase() || wtx.IsCoinStake())
                {
                    if (wtx.GetDepthInMainChain() < 1)
                        entry.push_back(Pair("category", "orphan"));
                    else
                    if (wtx.GetBlocksToMaturity() > 0)
                        entry.push_back(Pair("category", "immature"));
                    else
                        entry.push_back(Pair("category", "generate"));
                } else
                {
                    entry.push_back(Pair("category", "receive"));
                };

                if (!wtx.IsCoinStake())
                {
                    entry.push_back(Pair("amount", ValueFromAmount(destination.amount)));
                } else
                {
                    entry.push_back(Pair("amount", ValueFromAmount(-nFee)));
                    stop = true; // only one coinstake output
                };
                if (destination.vout)
                    entry.push_back(Pair("vout", (int)destination.vout.value_or(-1)));
                entry.push_back(Pair("currency", (destination.currency == PRIVATE ? "PRIVATE" : "PUBLIC")));
                if (!destination.narration.empty())
                    entry.push_back(Pair("narration", destination.narration));
                if (fLong)
                    WalletTxToJSON(wtx, entry, false);
                ret.push_back(entry);
            };
            if (stop)
                break;
        };
    };
}

void AcentryToJSON(const CAccountingEntry& acentry, const std::string& strAccount, Array& ret)
{
    bool fAllAccounts = (strAccount == std::string("*"));

    if (fAllAccounts || acentry.strAccount == strAccount)
    {
        Object entry;
        entry.push_back(Pair("account", acentry.strAccount));
        entry.push_back(Pair("category", "move"));
        entry.push_back(Pair("time", (int64_t)acentry.nTime));
        entry.push_back(Pair("amount", ValueFromAmount(acentry.nCreditDebit)));
        entry.push_back(Pair("otheraccount", acentry.strOtherAccount));
        entry.push_back(Pair("comment", acentry.strComment));
        ret.push_back(entry);
    };
}

Value listtransactions(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 4)
        throw std::runtime_error(
            "listtransactions [account] [count=10] [from=0] [show_coinstake=1]\n"
            "Returns up to [count] most recent transactions skipping the first [from] transactions for account [account].");

    // listtransactions "*" 20 0 0
    std::string strAccount = "*";
    if (params.size() > 0)
        strAccount = params[0].get_str();
    int nCount = 10;
    if (params.size() > 1)
        nCount = params[1].get_int();
    int nFrom = 0;
    if (params.size() > 2)
        nFrom = params[2].get_int();

    bool fShowCoinstake = true;
    if (params.size() > 3)
    {
        std::string value   = params[3].get_str();
        if (IsStringBoolNegative(value))
            fShowCoinstake = false;
    };

    if (nCount < 0)
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Negative count");
    if (nFrom < 0)
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Negative from");

    Array ret;

    std::list<CAccountingEntry> acentries;
    CWallet::TxItems txOrdered = pwalletMain->OrderedTxItems(acentries, strAccount, fShowCoinstake);

    // iterate backwards until we have nCount items to return:
    for (CWallet::TxItems::reverse_iterator it = txOrdered.rbegin(); it != txOrdered.rend(); ++it)
    {
        CWalletTx *const pwtx = (*it).second.first;

        if (pwtx != 0)
            ListTransactions(*pwtx, strAccount, 0, true, ret);
        CAccountingEntry *const pacentry = (*it).second.second;

        if (pacentry != 0)
            AcentryToJSON(*pacentry, strAccount, ret);

        if ((int)ret.size() >= (nCount+nFrom)) break;
    }
    // ret is newest to oldest

    if (nFrom > (int)ret.size())
        nFrom = ret.size();
    if ((nFrom + nCount) > (int)ret.size())
        nCount = ret.size() - nFrom;
    Array::iterator first = ret.begin();
    std::advance(first, nFrom);
    Array::iterator last = ret.begin();
    std::advance(last, nFrom+nCount);

    if (last != ret.end()) ret.erase(last, ret.end());
    if (first != ret.begin()) ret.erase(ret.begin(), first);

    std::reverse(ret.begin(), ret.end()); // Return oldest to newest

    return ret;
}

Value listaccounts(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 1)
        throw std::runtime_error(
            "listaccounts [minconf=1]\n"
            "Returns Object that has account names as keys, account balances as values.");

    accountingDeprecationCheck();

    int nMinDepth = 1;
    if (params.size() > 0)
        nMinDepth = params[0].get_int();

    std::map<std::string, int64_t> mapAccountBalances;
    BOOST_FOREACH(const PAIRTYPE(CTxDestination, std::string)& entry, pwalletMain->mapAddressBook)
    {
        if (IsDestMine(*pwalletMain, entry.first)) // This address belongs to me
            mapAccountBalances[entry.second] = 0;
    };

    for (std::map<uint256, CWalletTx>::iterator it = pwalletMain->mapWallet.begin(); it != pwalletMain->mapWallet.end(); ++it)
    {
        const CWalletTx& wtx = (*it).second;
        int64_t nFee;
        std::string strSentAccount;
        std::list<CTxDestinationDetail> listReceived;
        std::list<CTxDestinationDetail> listSent;
        int nDepth = wtx.GetDepthInMainChain();
        if (nDepth < 0)
            continue;

        wtx.GetDestinationDetails(listReceived, listSent, nFee, strSentAccount);
        mapAccountBalances[strSentAccount] -= nFee;

        for(const auto & destination : listSent)
            mapAccountBalances[strSentAccount] -= destination.amount;

        if (nDepth >= nMinDepth && wtx.GetBlocksToMaturity() == 0)
        {
            for(const auto & destination : listReceived)
                if (pwalletMain->mapAddressBook.count(destination.address))
                    mapAccountBalances[pwalletMain->mapAddressBook[destination.address]] += destination.amount;
                else
                    mapAccountBalances[""] += destination.amount;
        };
    };

    std::list<CAccountingEntry> acentries;
    CWalletDB(pwalletMain->strWalletFile).ListAccountCreditDebit("*", acentries);
    BOOST_FOREACH(const CAccountingEntry& entry, acentries)
        mapAccountBalances[entry.strAccount] += entry.nCreditDebit;

    Object ret;
    BOOST_FOREACH(const PAIRTYPE(std::string, int64_t)& accountBalance, mapAccountBalances)
    {
        ret.push_back(Pair(accountBalance.first, ValueFromAmount(accountBalance.second)));
    };
    return ret;
}

Value listsinceblock(const Array& params, bool fHelp)
{
    if (fHelp)
        throw std::runtime_error(
            "listsinceblock [blockhash] [target-confirmations]\n"
            "Get all transactions in blocks since block [blockhash], or all transactions if omitted");

    CBlockIndex *pindex = NULL;
    int target_confirms = 1;

    if (params.size() > 0)
    {
        uint256 blockId = 0;

        blockId.SetHex(params[0].get_str());
        pindex = CBlockLocator(blockId).GetBlockIndex();
    };

    if (params.size() > 1)
    {
        target_confirms = params[1].get_int();

        if (target_confirms < 1)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter");
    };

    int depth = pindex ? (1 + nBestHeight - pindex->nHeight) : -1;

    Array transactions;

    for (std::map<uint256, CWalletTx>::iterator it = pwalletMain->mapWallet.begin(); it != pwalletMain->mapWallet.end(); it++)
    {
        CWalletTx tx = (*it).second;

        if (depth == -1 || tx.GetDepthInMainChain() < depth)
            ListTransactions(tx, "*", 0, true, transactions);
    };

    uint256 lastblock;

    if (target_confirms == 1)
    {
        lastblock = hashBestChain;
    } else
    {
        int target_height = pindexBest->nHeight + 1 - target_confirms;

        CBlockIndex *block;
        for (block = pindexBest;
             block && block->nHeight > target_height;
             block = block->pprev)  { }

        lastblock = block ? block->GetBlockHash() : 0;
    };

    Object ret;
    ret.push_back(Pair("transactions", transactions));
    ret.push_back(Pair("lastblock", lastblock.GetHex()));

    return ret;
}

Value gettransaction(const Array& params, bool fHelp)
{
    if (fHelp || params.size() != 1)
        throw std::runtime_error(
            "gettransaction <txid>\n"
            "Get detailed information about <txid>");

    uint256 hash;
    hash.SetHex(params[0].get_str());

    Object entry;

    if (pwalletMain->mapWallet.count(hash))
    {
        const CWalletTx& wtx = pwalletMain->mapWallet[hash];

        TxToJSON(wtx, 0, entry);

        int64_t nCredit = wtx.GetCredit();
        int64_t nDebit = wtx.GetDebit();
        int64_t nNet = nCredit - nDebit;
        int64_t nFee = (wtx.IsFromMe() ? wtx.GetValueOut() - nDebit : 0);

        entry.push_back(Pair("amount", ValueFromAmount(nNet - nFee)));
        if (wtx.IsFromMe())
            entry.push_back(Pair("fee", ValueFromAmount(nFee)));

        WalletTxToJSON(wtx, entry);

        Array details;
        ListTransactions(pwalletMain->mapWallet[hash], "*", 0, false, details);
        entry.push_back(Pair("details", details));
    } else
    {
        CTransaction tx;
        uint256 hashBlock = 0;
        if (GetTransaction(hash, tx, hashBlock))
        {
            TxToJSON(tx, 0, entry);
            if (hashBlock == 0)
            {
                entry.push_back(Pair("confirmations", 0));
            } else
            {
                entry.push_back(Pair("blockhash", hashBlock.GetHex()));
                std::map<uint256, CBlockIndex*>::iterator mi = mapBlockIndex.find(hashBlock);
                if (mi != mapBlockIndex.end() && (*mi).second)
                {
                    CBlockIndex* pindex = (*mi).second;
                    if (pindex->IsInMainChain())
                        entry.push_back(Pair("confirmations", 1 + nBestHeight - pindex->nHeight));
                    else
                        entry.push_back(Pair("confirmations", 0));
                };
            };
        } else
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "No information available about transaction");
    };

    return entry;
}


Value backupwallet(const Array& params, bool fHelp)
{
    if (fHelp || params.size() != 1)
        throw std::runtime_error(
            "backupwallet <destination>\n"
            "Safely copies wallet.dat to destination, which can be a directory or a path with filename.");

    std::string strDest = params[0].get_str();
    if (!BackupWallet(*pwalletMain, strDest))
        throw JSONRPCError(RPC_WALLET_ERROR, "Error: Wallet backup failed!");

    return Value::null;
}


Value keypoolrefill(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 1)
        throw std::runtime_error(
            "keypoolrefill [new-size]\n"
            "Fills the keypool."
            + HelpRequiringPassphrase());

    unsigned int nSize = std::max(GetArg("-keypool", 100), (int64_t)0);
    if (params.size() > 0) {
        if (params[0].get_int() < 0)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, expected valid size");
        nSize = (unsigned int) params[0].get_int();
    }

    EnsureWalletIsUnlocked();

    pwalletMain->TopUpKeyPool(nSize);

    if (pwalletMain->GetKeyPoolSize() < nSize)
        throw JSONRPCError(RPC_WALLET_ERROR, "Error refreshing keypool.");

    return Value::null;
}

static void LockWallet(CWallet* pWallet)
{
    LOCK2(pWallet->cs_wallet, cs_nWalletUnlockTime);
    nWalletUnlockTime = 0;
    pWallet->Lock();
}

Value walletpassphrase(const Array& params, bool fHelp)
{
    if (pwalletMain->IsCrypted() && (fHelp || params.size() < 2 || params.size() > 3))
        throw std::runtime_error(
            "walletpassphrase <passphrase> <timeout> [stakingonly]\n"
            "Stores the wallet decryption key in memory for <timeout> seconds.\n"
            "if [stakingonly] is true sending functions are disabled.");
    if (fHelp)
        return true;
    if (!pwalletMain->IsCrypted())
        throw JSONRPCError(RPC_WALLET_WRONG_ENC_STATE, "Error: running with an unencrypted wallet, but walletpassphrase was called.");

    if (!pwalletMain->IsLocked())
        throw JSONRPCError(RPC_WALLET_ALREADY_UNLOCKED, "Error: Wallet is already unlocked, use walletlock first if need to change unlock settings.");

	if (!IsRPCServerRunning()) {
		throw JSONRPCError(RPC_SERVER_NOT_STARTED, "Error: To use the walletpassphrase you need to start the wallet with argument -server. Start the wallet with -server argument and try again.\n");
	}

    // Note that the walletpassphrase is stored in params[0] which is not mlock()ed
    SecureString strWalletPass;
    strWalletPass.reserve(100);
    // TODO: get rid of this .c_str() by implementing SecureString::operator=(std::string)
    // Alternately, find a way to make params[0] mlock()'d to begin with.
    strWalletPass = params[0].get_str().c_str();

    if (strWalletPass.length() > 0)
    {
        if (!pwalletMain->Unlock(strWalletPass))
            throw JSONRPCError(RPC_WALLET_PASSPHRASE_INCORRECT, "Error: The wallet passphrase entered was incorrect.");
    } else
    {
        throw std::runtime_error(
            "walletpassphrase <passphrase> <timeout>\n"
            "Stores the wallet decryption key in memory for <timeout> seconds.");
    };

    pwalletMain->TopUpKeyPool();
    int64_t nSleepTime = params[1].get_int64();
    LOCK(cs_nWalletUnlockTime);
    nWalletUnlockTime = GetTime() + nSleepTime;
    try {
        RPCRunLater("lockwallet", boost::bind(LockWallet, pwalletMain), nSleepTime);
    } catch (std::runtime_error &e) {
        throw e;
    }

    // ppcoin: if user OS account compromised prevent trivial sendmoney commands
    if (params.size() > 2)
        fWalletUnlockStakingOnly = params[2].get_bool();
    else
        fWalletUnlockStakingOnly = false;

    return Value::null;
}


Value walletpassphrasechange(const Array& params, bool fHelp)
{
    if (pwalletMain->IsCrypted() && (fHelp || params.size() != 2))
        throw std::runtime_error(
            "walletpassphrasechange <oldpassphrase> <newpassphrase>\n"
            "Changes the wallet passphrase from <oldpassphrase> to <newpassphrase>.");
    if (fHelp)
        return true;
    if (!pwalletMain->IsCrypted())
        throw JSONRPCError(RPC_WALLET_WRONG_ENC_STATE, "Error: running with an unencrypted wallet, but walletpassphrasechange was called.");

    // TODO: get rid of these .c_str() calls by implementing SecureString::operator=(std::string)
    // Alternately, find a way to make params[0] mlock()'d to begin with.
    SecureString strOldWalletPass;
    strOldWalletPass.reserve(100);
    strOldWalletPass = params[0].get_str().c_str();

    SecureString strNewWalletPass;
    strNewWalletPass.reserve(100);
    strNewWalletPass = params[1].get_str().c_str();

    if (strOldWalletPass.length() < 1 || strNewWalletPass.length() < 1)
        throw std::runtime_error(
            "walletpassphrasechange <oldpassphrase> <newpassphrase>\n"
            "Changes the wallet passphrase from <oldpassphrase> to <newpassphrase>.");

    if (!pwalletMain->ChangeWalletPassphrase(strOldWalletPass, strNewWalletPass))
        throw JSONRPCError(RPC_WALLET_PASSPHRASE_INCORRECT, "Error: The wallet passphrase entered was incorrect.");

    return Value::null;
}


Value walletlock(const Array& params, bool fHelp)
{
    if (pwalletMain->IsCrypted() && (fHelp || params.size() != 0))
        throw std::runtime_error(
            "walletlock\n"
            "Removes the wallet encryption key from memory, locking the wallet.\n"
            "After calling this method, you will need to call walletpassphrase again\n"
            "before being able to call any methods which require the wallet to be unlocked.");
    if (fHelp)
        return true;
    if (!pwalletMain->IsCrypted())
        throw JSONRPCError(RPC_WALLET_WRONG_ENC_STATE, "Error: running with an unencrypted wallet, but walletlock was called.");

    {
        LOCK(cs_nWalletUnlockTime);
        pwalletMain->Lock();
        nWalletUnlockTime = 0;
    }

    return Value::null;
}


Value encryptwallet(const Array& params, bool fHelp)
{
    if (!pwalletMain->IsCrypted() && (fHelp || params.size() != 1))
        throw std::runtime_error(
            "encryptwallet <passphrase>\n"
            "Encrypts the wallet with <passphrase>.");
    if (fHelp)
        return true;
    if (pwalletMain->IsCrypted())
        throw JSONRPCError(RPC_WALLET_WRONG_ENC_STATE, "Error: running with an encrypted wallet, but encryptwallet was called.");

    // TODO: get rid of this .c_str() by implementing SecureString::operator=(std::string)
    // Alternately, find a way to make params[0] mlock()'d to begin with.
    SecureString strWalletPass;
    strWalletPass.reserve(100);
    strWalletPass = params[0].get_str().c_str();

    if (strWalletPass.length() < 1)
        throw std::runtime_error(
            "encryptwallet <passphrase>\n"
            "Encrypts the wallet with <passphrase>.");

    if (!pwalletMain->EncryptWallet(strWalletPass))
        throw JSONRPCError(RPC_WALLET_ENCRYPTION_FAILED, "Error: Failed to encrypt the wallet.");

    // BDB seems to have a bad habit of writing old data into
    // slack space in .dat files; that is bad if the old data is
    // unencrypted private keys. So:
    StartShutdown();
    return "wallet encrypted; ALIAS server stopping, restart to run with encrypted wallet.  The keypool has been flushed, you need to make a new backup.";
}

class DescribeAddressVisitor : public boost::static_visitor<Object>
{
public:
    Object operator()(const CNoDestination &dest) const { return Object(); }

    Object operator()(const CKeyID &keyID) const {
        Object obj;
        CPubKey vchPubKey;
        pwalletMain->GetPubKey(keyID, vchPubKey);
        obj.push_back(Pair("isscript", false));
        obj.push_back(Pair("pubkey", HexStr(vchPubKey)));
        obj.push_back(Pair("iscompressed", vchPubKey.IsCompressed()));
        return obj;
    }

    Object operator()(const CScriptID &scriptID) const {
        Object obj;
        obj.push_back(Pair("isscript", true));
        CScript subscript;
        pwalletMain->GetCScript(scriptID, subscript);
        std::vector<CTxDestination> addresses;
        txnouttype whichType;
        int nRequired;
        ExtractDestinations(subscript, whichType, addresses, nRequired);
        obj.push_back(Pair("script", GetTxnOutputType(whichType)));
        obj.push_back(Pair("hex", HexStr(subscript.begin(), subscript.end())));
        Array a;
        BOOST_FOREACH(const CTxDestination& addr, addresses)
            a.push_back(CBitcoinAddress(addr).ToString());
        obj.push_back(Pair("addresses", a));
        if (whichType == TX_MULTISIG)
            obj.push_back(Pair("sigsrequired", nRequired));
        return obj;
    }

    Object operator()(const CStealthAddress &sxAddr) const {
        Object obj;
        obj.push_back(Pair("todo - stealth address", true));
        return obj;
    }

    Object operator()(const CExtKeyPair &ek) const {
        Object obj;
        obj.push_back(Pair("todo - bip32 address", true));
        return obj;
    }
};

Value validateaddress(const Array& params, bool fHelp)
{
    if (fHelp || params.size() != 1)
        throw std::runtime_error(
            "validateaddress <public_address>\n"
            "Return information about <aliascoinaddress>.");

    CBitcoinAddress address(params[0].get_str());
    bool isValid = address.IsValid();

    Object ret;
    ret.push_back(Pair("isvalid", isValid));
    if (isValid)
    {
        CTxDestination dest = address.Get();
        std::string currentAddress = address.ToString();
        ret.push_back(Pair("address", currentAddress));
        bool fMine = IsDestMine(*pwalletMain, dest);
        ret.push_back(Pair("ismine", fMine));
        if (fMine)
        {
            Object detail = boost::apply_visitor(DescribeAddressVisitor(), dest);
            ret.insert(ret.end(), detail.begin(), detail.end());
        };

        if (pwalletMain->mapAddressBook.count(dest))
            ret.push_back(Pair("account", pwalletMain->mapAddressBook[dest]));
    }
    return ret;
}

Value validatepubkey(const Array& params, bool fHelp)
{
    if (fHelp || !params.size() || params.size() > 2)
        throw std::runtime_error(
            "validatepubkey <publicaddress_pubkey>\n"
            "Return information about <publicaddress_pubkey>.");

    std::vector<unsigned char> vchPubKey = ParseHex(params[0].get_str());
    CPubKey pubKey(vchPubKey);

    bool isValid = pubKey.IsValid();
    bool isCompressed = pubKey.IsCompressed();
    CKeyID keyID = pubKey.GetID();

    CBitcoinAddress address;
    address.Set(keyID);

    Object ret;
    ret.push_back(Pair("isvalid", isValid));
    if (isValid)
    {
        CTxDestination dest = address.Get();
        std::string currentAddress = address.ToString();
        ret.push_back(Pair("address", currentAddress));
        bool fMine = IsDestMine(*pwalletMain, dest);
        ret.push_back(Pair("ismine", fMine));
        ret.push_back(Pair("iscompressed", isCompressed));
        if (fMine)
        {
            Object detail = boost::apply_visitor(DescribeAddressVisitor(), dest);
            ret.insert(ret.end(), detail.begin(), detail.end());
        };
        if (pwalletMain->mapAddressBook.count(dest))
            ret.push_back(Pair("account", pwalletMain->mapAddressBook[dest]));
    };
    return ret;
}

// ppcoin: reserve balance from being staked for network protection
Value reservebalance(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 2)
        throw std::runtime_error(
            "reservebalance [<reserve> [amount]]\n"
            "<reserve> is true or false to turn balance reserve on or off.\n"
            "<amount> is a real and rounded to cent.\n"
            "Set reserve amount not participating in network protection.\n"
            "If no parameters provided current setting is printed.\n");

    if (params.size() > 0)
    {
        bool fReserve = params[0].get_bool();
        if (fReserve)
        {
            if (params.size() == 1)
                throw std::runtime_error("must provide amount to reserve balance.\n");
            int64_t nAmount = AmountFromValue(params[1]);
            nAmount = (nAmount / CENT) * CENT;  // round to cent
            if (nAmount < 0)
                throw std::runtime_error("amount cannot be negative.\n");
            nReserveBalance = nAmount;
        } else
        {
            if (params.size() > 1)
                throw std::runtime_error("cannot specify amount to turn off reserve.\n");
            nReserveBalance = 0;
        }
    }

    Object result;
    result.push_back(Pair("reserve", (nReserveBalance > 0)));
    result.push_back(Pair("amount", ValueFromAmount(nReserveBalance)));
    return result;
}


// ppcoin: check wallet integrity
Value checkwallet(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 0)
        throw std::runtime_error(
            "checkwallet\n"
            "Check wallet for integrity.\n");

    int nMismatchSpent;
    int64_t nBalanceInQuestion;
    pwalletMain->FixSpentCoins(nMismatchSpent, nBalanceInQuestion, true);
    Object result;
    if (nMismatchSpent == 0)
    {
        result.push_back(Pair("wallet check passed", true));
    } else
    {
        result.push_back(Pair("mismatched spent coins", nMismatchSpent));
        result.push_back(Pair("amount in question", ValueFromAmount(nBalanceInQuestion)));
    };
    return result;
}


// ppcoin: repair wallet
Value repairwallet(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 0)
        throw std::runtime_error(
            "repairwallet\n"
            "Repair wallet if checkwallet reports any problem.\n");

    int nMismatchSpent;
    int64_t nBalanceInQuestion;
    pwalletMain->FixSpentCoins(nMismatchSpent, nBalanceInQuestion);
    Object result;
    if (nMismatchSpent == 0)
    {
        result.push_back(Pair("wallet check passed", true));
    } else
    {
        result.push_back(Pair("mismatched spent coins", nMismatchSpent));
        result.push_back(Pair("amount affected by repair", ValueFromAmount(nBalanceInQuestion)));
    }
    return result;
}

// NovaCoin: resend unconfirmed wallet transactions
Value resendtx(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 1)
        throw std::runtime_error(
            "resendtx\n"
            "Re-send unconfirmed transactions.\n"
        );

    ResendWalletTransactions(true);

    return Value::null;
}

// ppcoin: make a public-private key pair
Value makekeypair(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 1)
        throw std::runtime_error(
            "makekeypair [prefix]\n"
            "Make a public/private key pair.\n"
            "[prefix] is optional preferred prefix for the public key.\n");

    std::string strPrefix = "";
    if (params.size() > 0)
        strPrefix = params[0].get_str();

    CKey key;
    key.MakeNewKey(false);

    CPrivKey vchPrivKey = key.GetPrivKey();
    Object result;
    result.push_back(Pair("PrivateKey", HexStr<CPrivKey::iterator>(vchPrivKey.begin(), vchPrivKey.end())));
    result.push_back(Pair("PublicKey", HexStr(key.GetPubKey())));
    return result;
}



Value getnewprivateaddress(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 1)
        throw std::runtime_error(
            "getnewprivateaddress [label]\n"
            "Returns a new ALIAS private address for receiving payments anonymously."
            + HelpRequiringPassphrase());

    if (pwalletMain->IsLocked())
        throw std::runtime_error("Failed: Wallet must be unlocked.");

    std::string sLabel;
    if (params.size() > 0)
        sLabel = params[0].get_str();


    CEKAStealthKey akStealth;
    std::string sError;

    if (0 != pwalletMain->NewStealthKeyFromAccount(sLabel, akStealth))
        throw std::runtime_error("NewStealthKeyFromAccount failed.");
    return akStealth.ToStealthAddress();
}

Value listprivateaddresses(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 1)
        throw std::runtime_error(
            "listprivateaddresses [show_secrets=0]\n"
            "List owned stealth addresses.\n"
            "\"addresses\" repeats them as an array: the other keys repeat, which JSON clients cannot read.");

    bool fShowSecrets = false;

    if (params.size() > 0)
    {
        std::string str = params[0].get_str();

        if (IsStringBoolNegative(str))
            fShowSecrets = false;
        else
            fShowSecrets = true;
    };

    if (fShowSecrets)
        EnsureWalletIsUnlocked();

    Object result;
    Array addresses;
    auto addAddress = [&](const std::string &sAddress, const std::string &sLabel)
    {
        Object o;
        o.push_back(Pair("address", sAddress));
        o.push_back(Pair("label", sLabel));
        addresses.push_back(o);
    };

    ExtKeyAccountMap::const_iterator mi;
    for (mi = pwalletMain->mapExtAccounts.begin(); mi != pwalletMain->mapExtAccounts.end(); ++mi)
    {
        CExtKeyAccount *ea = mi->second;

        if (ea->mapStealthKeys.size() < 1)
            continue;
        result.push_back(Pair("Account", ea->sLabel));

        AccStealthKeyMap::iterator it;
        for (it = ea->mapStealthKeys.begin(); it != ea->mapStealthKeys.end(); ++it)
        {
            const CEKAStealthKey &aks = it->second;
            addAddress(aks.ToStealthAddress(), aks.sLabel);
            if (fShowSecrets)
            {
                Object objA;
                objA.push_back(Pair("Label        ", aks.sLabel));
                objA.push_back(Pair("Address      ", aks.ToStealthAddress()));
                objA.push_back(Pair("Scan Secret  ", HexStr(aks.skScan.begin(), aks.skScan.end())));

                std::string sSpend;
                CStoredExtKey *sekAccount = ea->ChainAccount();
                if (sekAccount && !sekAccount->fLocked)
                {
                    CKey skSpend;
                    if (ea->GetKey(aks.akSpend, skSpend))
                        sSpend = HexStr(skSpend.begin(), skSpend.end());
                    else
                        sSpend = "Extract failed.";
                } else
                {
                    sSpend = "Account Locked.";
                };
                objA.push_back(Pair("Spend Secret ", sSpend));

                result.push_back(Pair("Stealth Address", objA));
            } else
            {
                result.push_back(Pair("Stealth Address", aks.ToStealthAddress() + " - " + aks.sLabel));
            };
        };
    };

    if (pwalletMain->stealthAddresses.size() > 0)
        result.push_back(Pair("Account", "Legacy"));
    std::set<CStealthAddress>::iterator it;
    for (it = pwalletMain->stealthAddresses.begin(); it != pwalletMain->stealthAddresses.end(); ++it)
    {
        if (it->scan_secret.size() < 1)
            continue; // stealth address is not owned

        addAddress(it->Encoded(), it->label);
        if (fShowSecrets)
        {
            Object objA;
            objA.push_back(Pair("Label        ", it->label));
            objA.push_back(Pair("Address      ", it->Encoded()));
            objA.push_back(Pair("Scan Secret  ", HexStr(it->scan_secret.begin(), it->scan_secret.end())));
            objA.push_back(Pair("Spend Secret ", HexStr(it->spend_secret.begin(), it->spend_secret.end())));
            result.push_back(Pair("Stealth Address", objA));
        } else
        {
            result.push_back(Pair("Stealth Address", it->Encoded() + " - " + it->label));
        };
    };

    result.push_back(Pair("addresses", addresses));
    return result;
}

Value importprivateaddress(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 2)
        throw std::runtime_error(
            "importprivateaddress <scan_secret> <spend_secret> [label]\n"
            "Import an owned stealth addresses."
            + HelpRequiringPassphrase());

    if (pwalletMain->IsLocked())
        throw std::runtime_error("Failed: Wallet must be unlocked.");

    std::string sScanSecret  = params[0].get_str();
    std::string sSpendSecret = params[1].get_str();
    std::string sLabel;


    if (params.size() > 2)
    {
        sLabel = params[2].get_str();
    };

    std::vector<uint8_t> vchScanSecret;
    std::vector<uint8_t> vchSpendSecret;

    if (IsHex(sScanSecret))
    {
        vchScanSecret = ParseHex(sScanSecret);
    } else
    {
        if (!DecodeBase58(sScanSecret, vchScanSecret))
            throw std::runtime_error("Could not decode scan secret as hex or base58.");
    };

    if (IsHex(sSpendSecret))
    {
        vchSpendSecret = ParseHex(sSpendSecret);
    } else
    {
        if (!DecodeBase58(sSpendSecret, vchSpendSecret))
            throw std::runtime_error("Could not decode spend secret as hex or base58.");
    };

    if (vchScanSecret.size() != 32)
        throw std::runtime_error("Scan secret is not 32 bytes.");
    if (vchSpendSecret.size() != 32)
        throw std::runtime_error("Spend secret is not 32 bytes.");


    ec_secret scan_secret;
    ec_secret spend_secret;

    memcpy(&scan_secret.e[0], &vchScanSecret[0], 32);
    memcpy(&spend_secret.e[0], &vchSpendSecret[0], 32);

    ec_point scan_pubkey, spend_pubkey;
    if (SecretToPublicKey(scan_secret, scan_pubkey) != 0)
        throw std::runtime_error("Could not get scan public key.");

    if (SecretToPublicKey(spend_secret, spend_pubkey) != 0)
        throw std::runtime_error("Could not get spend public key.");


    CStealthAddress sxAddr;
    sxAddr.label = sLabel;
    sxAddr.scan_pubkey = scan_pubkey;
    sxAddr.spend_pubkey = spend_pubkey;

    sxAddr.scan_secret = vchScanSecret;
    sxAddr.spend_secret = vchSpendSecret;

    Object result;
    bool fFound = false;
    // -- find if address already exists
    std::set<CStealthAddress>::iterator it;
    for (it = pwalletMain->stealthAddresses.begin(); it != pwalletMain->stealthAddresses.end(); ++it)
    {
        CStealthAddress &sxAddrIt = const_cast<CStealthAddress&>(*it);
        if (sxAddrIt.scan_pubkey == sxAddr.scan_pubkey
            && sxAddrIt.spend_pubkey == sxAddr.spend_pubkey)
        {
            if (sxAddrIt.scan_secret.size() < 1)
            {
                sxAddrIt.scan_secret = sxAddr.scan_secret;
                sxAddrIt.spend_secret = sxAddr.spend_secret;
                fFound = true; // update stealth address with secrets
                break;
            };

            result.push_back(Pair("result", "Import failed - stealth address exists."));
            return result;
        };
    };

    if (fFound)
    {
        result.push_back(Pair("result", "Success, updated " + sxAddr.Encoded()));
    } else
    {
        pwalletMain->stealthAddresses.insert(sxAddr);
        result.push_back(Pair("result", "Success, imported " + sxAddr.Encoded()));
    };


    if (!pwalletMain->AddStealthAddress(sxAddr))
        throw std::runtime_error("Could not save to wallet.");

    return result;
}

Value clearwallettransactions(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 1)
        throw std::runtime_error(
            "clearwallettransactions [unaccepted]\n"
                "[unaccepted] optional to deleted unaccepted stakes only\n"
            "delete all transactions from wallet - reload with scanforalltxns\n"
            "Warning: Backup your wallet first!");

    bool fUnaccepted = false;
    if (params.size() > 0)
        fUnaccepted = params[0].get_bool();

    uint32_t nTransactions = pwalletMain->ClearWalletTransactions(fUnaccepted);

    Object result;
    char cbuf[256];

    snprintf(cbuf, sizeof(cbuf), "Removed %u transactions.", nTransactions);
    result.push_back(Pair("complete", std::string(cbuf)));
    result.push_back(Pair("", "Reload with scanforalltxns, reindex or re-download blockchain."));

    return result;
}

Value scanforalltxns(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 1)
        throw std::runtime_error(
            "scanforalltxns [fromHeight]\n"
            "Scan blockchain for owned transactions.");

    if (nNodeMode != NT_FULL)
        throw std::runtime_error("Can't run in thin mode.");

    if (pwalletMain->IsLocked())
        throw JSONRPCError(RPC_WALLET_UNLOCK_NEEDED, "Error: Please enter the wallet passphrase with walletpassphrase first.");

    Object result;
    int32_t nFromHeight = 0;

    CBlockIndex *pindex = pindexGenesisBlock;

    if (params.size() > 0)
        nFromHeight = params[0].get_int();

    if (nFromHeight > 0)
    {
        pindex = mapBlockIndex[hashBestChain];
        while (pindex->nHeight > nFromHeight
            && pindex->pprev)
            pindex = pindex->pprev;
    };

    if (pindex == NULL)
        throw std::runtime_error("Genesis Block is not set.");

    pwalletMain->nStealth = 0;
    pwalletMain->nFoundStealth = 0;

    {
        LOCK2(cs_main, pwalletMain->cs_wallet);

        pwalletMain->MarkDirty();
        pwalletMain->ScanForWalletTransactions(pindex, true);
        pwalletMain->ReacceptWalletTransactions();

    } // cs_main, pwalletMain->cs_wallet

    LogPrintf("Found %u stealth transactions in blockchain.\n", pwalletMain->nStealth);
    LogPrintf("Found %u new owned stealth transactions.\n", pwalletMain->nFoundStealth);

    char cbuf[256];
    snprintf(cbuf, sizeof(cbuf), "%u new stealth transactions.", pwalletMain->nFoundStealth);

    result.push_back(Pair("result", "Scan complete."));
    result.push_back(Pair("found", std::string(cbuf)));

    return result;
}

Value sendpublictoprivate(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 2 || params.size() > 5)
        throw std::runtime_error(
            "sendpublictoprivate <private_address> <amount> [narration] [comment] [comment-to]\n"
            "<amount> is a real number and is rounded to the nearest 0.000001"
            + HelpRequiringPassphrase());

    if (pwalletMain->IsLocked())
        throw JSONRPCError(RPC_WALLET_UNLOCK_NEEDED, "Error: Please enter the wallet passphrase with walletpassphrase first.");

    std::string sEncoded = params[0].get_str();

    int64_t nAmount = AmountFromValue(params[1]);

    std::string sNarr;
    if (params.size() > 2 && params[2].type() != null_type && !params[2].get_str().empty())
        sNarr = params[2].get_str();

    if (sNarr.length() > 24)
        throw std::runtime_error("Narration must be 24 characters or less.");

    CStealthAddress sxAddr;

    if (!sxAddr.SetEncoded(sEncoded))
        throw std::runtime_error("Invalid ALIAS private address.");

    // -- Check that we own the recipient address (XSPEC to SPECTRE only allowed for transformation)
    if (!pwalletMain->IsMine(sxAddr)) {
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Transfer ALIAS from public to private is only allowed within your account.");
    }

    CWalletTx wtx;
    if (params.size() > 3 && params[3].type() != null_type && !params[3].get_str().empty())
        wtx.mapValue["comment"] = params[3].get_str();
    if (params.size() > 4 && params[4].type() != null_type && !params[4].get_str().empty())
        wtx.mapValue["to"]      = params[4].get_str();

    std::string sError;
    if (!pwalletMain->SendSpecToAnon(sxAddr, nAmount, sNarr, wtx, sError))
    {
        LogPrintf("SendSpecToAnon failed %s\n", sError.c_str());
        throw JSONRPCError(RPC_WALLET_ERROR, sError);
    };
    return wtx.GetHash().GetHex();
}

Value sendprivate(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 3 || params.size() > 6)
        throw std::runtime_error(
            "sendprivate <private_address> <amount> <ring_size> [narration] [comment] [comment-to]\n"
            "<amount> is a real number and is rounded to the nearest 0.000001\n"
            "<ring_size> is a number of outputs of the same amount to include in the signature\n"
            "  warning: using a ring_size other than 10 is not possible"
            + HelpRequiringPassphrase());

    if (pwalletMain->IsLocked())
        throw JSONRPCError(RPC_WALLET_UNLOCK_NEEDED, "Error: Please enter the wallet passphrase with walletpassphrase first.");

    std::string sEncoded = params[0].get_str();
    int64_t nAmount = AmountFromValue(params[1]);

    uint32_t nRingSize = (uint32_t)params[2].get_int();

    Object result;
    std::ostringstream ssThrow;
    auto [nMinRingSize, nMaxRingSize] = GetRingSizeMinMax();
    if (nRingSize < nMinRingSize || nRingSize > nMaxRingSize)
    {
        if (nMinRingSize == nMaxRingSize)
            ssThrow << "Ring size must be = " << nMinRingSize << ".";
        else
            ssThrow << "Ring size must be >= " << nMinRingSize << " and <= " << nMaxRingSize << ".";
        throw std::runtime_error(ssThrow.str());
    }


    std::string sNarr;
    if (params.size() > 3 && params[3].type() != null_type && !params[3].get_str().empty())
        sNarr = params[3].get_str();

    if (sNarr.length() > 24)
        throw std::runtime_error("Narration must be 24 characters or less.");

    CStealthAddress sxAddr;

    if (!sxAddr.SetEncoded(sEncoded))
        throw std::runtime_error("Invalid ALIAS private address.");

    CWalletTx wtx;
    if (params.size() > 4 && params[4].type() != null_type && !params[4].get_str().empty())
        wtx.mapValue["comment"] = params[4].get_str();
    if (params.size() > 5 && params[5].type() != null_type && !params[5].get_str().empty())
        wtx.mapValue["to"]      = params[5].get_str();


    std::string sError;
    if (!pwalletMain->SendAnonToAnon(sxAddr, nAmount, nRingSize, sNarr, wtx, sError))
    {
        LogPrintf("SendAnonToAnon failed %s\n", sError.c_str());
        throw JSONRPCError(RPC_WALLET_ERROR, sError);
    };

    if (result.size() > 0)
    {
        result.push_back(Pair("txid", wtx.GetHash().ToString()));
        return result;
    }
    return wtx.GetHash().GetHex();
}

Value sendprivatetopublic(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 3 || params.size() > 6)
        throw std::runtime_error(
            "sendprivatetopublic <private_address> <amount> <ring_size> [narration] [comment] [comment-to]\n"
            "<amount> is a real number and is rounded to the nearest 0.000001\n"
            "<ring_size> is a number of outputs of the same amount to include in the signature\n"
            "  warning: using a ring_size other than 10 is not possible"
            + HelpRequiringPassphrase());

    if (pwalletMain->IsLocked())
        throw JSONRPCError(RPC_WALLET_UNLOCK_NEEDED, "Error: Please enter the wallet passphrase with walletpassphrase first.");

    std::string sEncoded = params[0].get_str();
    int64_t nAmount = AmountFromValue(params[1]);

    uint32_t nRingSize = (uint32_t)params[2].get_int();

    std::ostringstream ssThrow;
    auto [nMinRingSize, nMaxRingSize] = GetRingSizeMinMax();
    if (nRingSize < nMinRingSize || nRingSize > nMaxRingSize)
    {
        if (nMinRingSize == nMaxRingSize)
            ssThrow << "Ring size must be = " << nMinRingSize << ".";
        else
            ssThrow << "Ring size must be >= " << nMinRingSize << " and <= " << nMaxRingSize << ".";
        throw std::runtime_error(ssThrow.str());
    }

    std::string sNarr;
    if (params.size() > 3 && params[3].type() != null_type && !params[3].get_str().empty())
        sNarr = params[3].get_str();

    if (sNarr.length() > 24)
        throw std::runtime_error("Narration must be 24 characters or less.");

    CStealthAddress sxAddr;

    if (!sxAddr.SetEncoded(sEncoded))
        throw std::runtime_error("Invalid ALIAS private address.");

    // -- Check that we own the recipient address (SPECTRE to XSPEC only allowed for transformation)
    if (!pwalletMain->IsMine(sxAddr)) {
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Transfer ALIAS from private to public is only allowed within your account.");
    }

    CWalletTx wtx;
    if (params.size() > 4 && params[4].type() != null_type && !params[4].get_str().empty())
        wtx.mapValue["comment"] = params[4].get_str();
    if (params.size() > 5 && params[5].type() != null_type && !params[5].get_str().empty())
        wtx.mapValue["to"]      = params[5].get_str();


    std::string sError;
    if (!pwalletMain->SendAnonToSpec(sxAddr, nAmount, nRingSize, sNarr, wtx, sError))
    {
        LogPrintf("SendAnonToSpec failed %s\n", sError.c_str());
        throw JSONRPCError(RPC_WALLET_ERROR, sError);
    };
    return wtx.GetHash().GetHex();
}

Value estimateprivatefee(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 2 || params.size() > 3)
        throw std::runtime_error(
            "estimateprivatefee <amount> <ring_size> [narration]\n"
            "<amount>is a real number and is rounded to the nearest 0.000001\n"
            "<ring_size> is a number of outputs of the same amount to include in the signature");

    int64_t nAmount = AmountFromValue(params[0]);

    uint32_t nRingSize = (uint32_t)params[1].get_int();

    std::ostringstream ssThrow;
    auto [nMinRingSize, nMaxRingSize] = GetRingSizeMinMax();
    if (nRingSize < nMinRingSize || nRingSize > nMaxRingSize)
    {
        if (nMinRingSize == nMaxRingSize)
            ssThrow << "Ring size must be = " << nMinRingSize << ".";
        else
            ssThrow << "Ring size must be >= " << nMinRingSize << " and <= " << nMaxRingSize << ".";
        throw std::runtime_error(ssThrow.str());
    }


    std::string sNarr;
    if (params.size() > 2 && params[2].type() != null_type && !params[2].get_str().empty())
        sNarr = params[2].get_str();

    if (sNarr.length() > 24)
        throw std::runtime_error("Narration must be 24 characters or less.");


    CWalletTx wtx;
    int64_t nFee = 0;
    std::string sError;
    if (!pwalletMain->EstimateAnonFee(nAmount, nRingSize, sNarr, wtx, nFee, sError))
    {
        LogPrintf("EstimateAnonFee failed %s\n", sError.c_str());
        throw JSONRPCError(RPC_WALLET_ERROR, sError);
    };

    uint32_t nBytes = ::GetSerializeSize(*(CTransaction*)&wtx, SER_NETWORK, PROTOCOL_VERSION);

    Object result;

    result.push_back(Pair("Estimated bytes", (int)nBytes));
    result.push_back(Pair("Estimated inputs", (int)wtx.vin.size()));
    result.push_back(Pair("Estimated outputs", (int)wtx.vout.size()));
    result.push_back(Pair("Estimated fee", ValueFromAmount(nFee)));

    return result;
}

Value privateoutputs(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 2)
        throw std::runtime_error(
            "privateoutputs [systemTotals] [show_immature_outputs]\n"
            "[systemTotals] if true displays the total no. of coins in the system.");

    if (nNodeMode != NT_FULL)
        throw std::runtime_error("Must be in full mode.");

    bool fSystemTotals = false;
    if (params.size() > 0)
    {
        std::string value   = params[0].get_str();
        if (IsStringBoolPositive(value))
            fSystemTotals = true;
    };

    CWallet::MaturityFilter nFilter = CWallet::MaturityFilter::FOR_SPENDING;
    if (params.size() > 1)
    {
        std::string value   = params[1].get_str();
        if (IsStringBoolPositive(value))
            nFilter = CWallet::MaturityFilter::NONE;
    };

    std::list<COwnedAnonOutput> lAvailableCoins;
    if (pwalletMain->ListUnspentAnonOutputs(lAvailableCoins, nFilter) != 0)
        throw std::runtime_error("ListUnspentAnonOutputs() failed.");


    Object result;

    if (!fSystemTotals)
    {
        result.push_back(Pair("No. of coins", "amount"));

        // -- mAvailableCoins is ordered by value
        char cbuf[256];
        int64_t nTotal = 0;
        int64_t nLast = 0;
        int nCount = 0;
        for (std::list<COwnedAnonOutput>::iterator it = lAvailableCoins.begin(); it != lAvailableCoins.end(); ++it)
        {
            if (nLast > 0 && it->nValue != nLast)
            {
                snprintf(cbuf, sizeof(cbuf), "%3d", nCount);
                result.push_back(Pair(cbuf, ValueFromAmount(nLast)));
                nCount = 0;
            };
            nCount++;
            nLast = it->nValue;
            nTotal += it->nValue;
        };

        if (nCount > 0)
        {
            snprintf(cbuf, sizeof(cbuf), "%3d", nCount);
            result.push_back(Pair(cbuf, ValueFromAmount(nLast)));
        };
        result.push_back(Pair("total", ValueFromAmount(nTotal)));
    } else
    {
        std::map<int64_t, int> mOutputCounts;
        for (std::list<COwnedAnonOutput>::iterator it = lAvailableCoins.begin(); it != lAvailableCoins.end(); ++it)
            mOutputCounts[it->nValue] = 0;

        if (pwalletMain->CountAnonOutputs(mOutputCounts, nFilter) != 0)
            throw std::runtime_error("CountAnonOutputs() failed.");

        result.push_back(Pair("No. of coins owned, No. of system coins available", "amount"));

        // -- lAvailableCoins is ordered by value
        int64_t nTotal = 0;
        int64_t nLast = 0;
        int64_t nCount = 0;
        int64_t nSystemCount;
        for (std::list<COwnedAnonOutput>::iterator it = lAvailableCoins.begin(); it != lAvailableCoins.end(); ++it)
        {
            if (nLast > 0 && it->nValue != nLast)
            {
                nSystemCount = mOutputCounts[nLast];
                std::string str = strprintf("%4d, %4d", nCount, nSystemCount);
                result.push_back(Pair(str, ValueFromAmount(nLast)));
                nCount = 0;
            };
            nCount++;
            nLast = it->nValue;
            nTotal += it->nValue;
        };

        if (nCount > 0)
        {
            nSystemCount = mOutputCounts[nLast];
            std::string str = strprintf("%4d, %4d", nCount, nSystemCount);
            result.push_back(Pair(str, ValueFromAmount(nLast)));
        };
        result.push_back(Pair("total currency owned", ValueFromAmount(nTotal)));
    }

    return result;
}

Value privateinfo(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 1)
        throw std::runtime_error(
            "privateinfo [recalculate]\n"
            "list outputs in system.");

    if (nNodeMode != NT_FULL)
        throw std::runtime_error("Must be in full mode.");

    bool fRecalculate = false;

    if (params.size() > 0)
    {
        std::string value   = params[0].get_str();
        if (IsStringBoolPositive(value))
            fRecalculate = true;
    };

    Object result;

    std::list<CAnonOutputCount> lOutputCounts;

    if (fRecalculate)
    {
        if (pwalletMain->CountAllAnonOutputs(lOutputCounts, nBestHeight) != 0)
            throw std::runtime_error("CountAllAnonOutputs() failed.");
    } else
    {
        // TODO: make mapAnonOutputStats a vector preinitialised with all possible coin values?
        for (auto & [nValue, anonOutputCount] : mapAnonOutputStats)
        {
            anonOutputCount.nValue = nValue; // make sure nValue is correctly set
            lOutputCounts.push_back(anonOutputCount);
        };
    };

    result.push_back(Pair("No.Exists, No.Mature, No.Unspends, No.Mixins, No.MixinsStaking, No.Stakes, No.Compromised, Compromised Height, Least Depth", "value"));


    // -- lOutputCounts is ordered by value
    char cbuf[256];
    int64_t nTotalCoins = 0;
    int64_t nTotalIn = 0, nOutputsIn = 0;
    int64_t nTotalOut = 0, nOutputsOut = 0;
    int64_t nTotalCompromised = 0, nOutputsCompromised = 0;
    int64_t nTotalMature = 0, nOutputsMature = 0;
    int64_t nTotalStakes = 0, nOutputsStakes = 0;
    for (std::list<CAnonOutputCount>::iterator it = lOutputCounts.begin(); it != lOutputCounts.end(); ++it)
    {
        snprintf(cbuf, sizeof(cbuf), "%5d, %5d, %5d, %5d, %5d, %5d, %5d, %5d, %3d",
                 it->nExists, it->nMature, it->nExists - it->nSpends, it->nMixins, it->nMixinsStaking, it->nStakes, it->nCompromised, it->nCompromisedHeight,
                 it->nLastHeight == 0 ? -1 : nBestHeight - it->nLastHeight + 1);
        result.push_back(Pair(cbuf, ValueFromAmount(it->nValue)));

        nTotalCoins += it->nExists;
        nTotalIn += it->nValue * it->nExists;
        nOutputsIn += it->nExists;
        nTotalOut += it->nValue * it->nSpends;
        nOutputsOut += it->nSpends;
        nTotalCompromised += it->nValue * it->nCompromised;
        nOutputsCompromised += it->nCompromised;
        nTotalMature += it->nValue * it->nMature;
        nOutputsMature += it->nMature;
        nTotalStakes += it->nValue * it->nStakes;
        nOutputsStakes += it->nStakes;
    };

    result.push_back(Pair("total outputs", nTotalCoins));
    result.push_back(Pair("total value", ValueFromAmount(nTotalIn)));
    result.push_back(Pair("total mature outputs", nOutputsMature));
    result.push_back(Pair("total mature value", ValueFromAmount(nTotalMature)));
    result.push_back(Pair("total spend outputs", nOutputsOut));
    result.push_back(Pair("total spend value", ValueFromAmount(nTotalOut)));
    result.push_back(Pair("total stake outputs", nOutputsStakes));
    result.push_back(Pair("total stake value", ValueFromAmount(nTotalStakes)));
    result.push_back(Pair("total compromised outputs", nOutputsCompromised));
    result.push_back(Pair("total compromised value", ValueFromAmount(nTotalCompromised)));

    return result;
}

// The 4.4.x Chain Data page read these counts from the Qt bridge
// (SpectreBridge::listAnonOutputs). With the GUI split off, the UI needs
// them over RPC; privateinfo and privateoutputs pack the numbers into
// JSON keys and leave out the mature counts.
Value listanonoutputs(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 0)
        throw std::runtime_error(
            "listanonoutputs\n"
            "Per coin value: owned and system-wide private output counts.");

    if (nNodeMode != NT_FULL)
        throw std::runtime_error("Must be in full mode.");

    std::map<int64_t, int> mOwnedOutputCounts;
    std::map<int64_t, int> mMatureOutputCounts;
    Object result;

    LOCK2(cs_main, pwalletMain->cs_wallet);

    if (pwalletMain->CountOwnedAnonOutputs(mOwnedOutputCounts, CWallet::MaturityFilter::NONE) != 0
        || pwalletMain->CountOwnedAnonOutputs(mMatureOutputCounts, CWallet::MaturityFilter::FOR_SPENDING) != 0)
        throw std::runtime_error("CountOwnedAnonOutputs() failed.");

    for (auto & [nValue, aoc] : mapAnonOutputStats)
    {
        Object anonOutput;
        anonOutput.push_back(Pair("owned_mature",          mMatureOutputCounts[nValue]));
        anonOutput.push_back(Pair("owned_outputs",         mOwnedOutputCounts[nValue]));
        anonOutput.push_back(Pair("system_mature",         aoc.nMature));
        anonOutput.push_back(Pair("system_compromised",    aoc.nCompromised));
        anonOutput.push_back(Pair("system_outputs",        aoc.nExists));
        anonOutput.push_back(Pair("system_spends",         aoc.nSpends));
        anonOutput.push_back(Pair("system_unspent",        aoc.nExists - aoc.nSpends));
        anonOutput.push_back(Pair("system_unspent_mature", aoc.numOfMatureUnspends()));
        anonOutput.push_back(Pair("system_mixins",         aoc.nExists - aoc.nCompromised));
        anonOutput.push_back(Pair("system_mixins_mature",  aoc.nMixins));
        anonOutput.push_back(Pair("system_mixins_staking", aoc.nMixinsStaking));
        if (aoc.nLastHeight == 0)
            anonOutput.push_back(Pair("least_depth", "-"));
        else
            anonOutput.push_back(Pair("least_depth", nBestHeight - aoc.nLastHeight + 1));
        result.push_back(Pair(std::to_string(nValue), anonOutput));
    }

    return result;
}

static bool compareTxnTime(const CWalletTx* pa, const CWalletTx* pb)
{
    return pa->nTime < pb->nTime;
};

Value txnreport(const Array& params, bool fHelp)
{
    if (fHelp || params.size() > 2)
        throw std::runtime_error(
            "txnreport [collate_amounts] [show_key_images]\n"
            "List transactions at output level.\n");

    bool fCollateAmounts = false;
    bool fShowKeyImage = false;

    // TODO: trust CWalletTx::vfSpent?

    if (params.size() > 0)
    {
        std::string value = params[0].get_str();
        if (IsStringBoolPositive(value))
            fCollateAmounts = true;
    };

    if (params.size() > 1)
    {
        std::string value = params[1].get_str();
        if (IsStringBoolPositive(value))
            fShowKeyImage = true;
    };

    int64_t nWalletIn = 0;      // total inputs from owned addresses
    int64_t nWalletOut = 0;     // total outputs from owned addresses

    Object result;
    {
        LOCK2(cs_main, pwalletMain->cs_wallet);

        std::list<CWalletTx*> listOrdered;
        for (std::map<uint256, CWalletTx>::iterator it = pwalletMain->mapWallet.begin(); it != pwalletMain->mapWallet.end(); ++it)
        {
            if (it->second.GetDepthInMainChain() > 0) // exclude txns not in the chain
                listOrdered.push_back(&it->second);
        };

        listOrdered.sort(compareTxnTime);

        std::list<CWalletTx*>::iterator it;

        Array headings;
        headings.push_back("When");
        headings.push_back("Txn Hash");
        headings.push_back("In/Output Type");
        headings.push_back("Txn Type");

        headings.push_back("Address");
        headings.push_back("Ring Size");

        if (fShowKeyImage)
            headings.push_back("Key Image");

        headings.push_back("Owned");
        headings.push_back("Spent");

        headings.push_back("Value In");
        headings.push_back("Value Out");

        if (fCollateAmounts)
        {
            headings.push_back("Wallet In");
            headings.push_back("Wallet Out");
        };

        result.push_back(Pair("headings", headings));

        if (pwalletMain->IsLocked())
        {
            result.push_back(Pair("warning", "Wallet is locked - owned inputs may not be detected correctly."));
        };

        Array lines;

        CTxDB txdb("r");
        CWalletDB walletdb(pwalletMain->strWalletFile, "r");

        char cbuf[256];
        for (it = listOrdered.begin(); it != listOrdered.end(); ++it)
        {
            CWalletTx* pwtx = (*it);

            Array entryTxn;
            entryTxn.push_back(getTimeString(pwtx->nTime, cbuf, sizeof(cbuf)));
            entryTxn.push_back(pwtx->GetHash().GetHex());

            bool fCoinBase = pwtx->IsCoinBase();
            bool fCoinStake = pwtx->IsCoinStake();

            for (uint32_t i = 0; i < pwtx->vin.size(); ++i)
            {
                const CTxIn& txin = pwtx->vin[i];

                int64_t nInputValue = 0;

                Array entry = entryTxn;

                std::string sAddr = "";
                std::string sKeyImage = "";
                bool fOwnCoin = false;
                int nRingSize = 0;
                if (pwtx->nVersion == ANON_TXN_VERSION
                    && txin.IsAnonInput())
                {
                    entry.push_back("ALIAS (private) in");
                    entry.push_back("");
                    std::vector<uint8_t> vchImage;
                    txin.ExtractKeyImage(vchImage);
                    nRingSize = txin.ExtractRingSize();

                    sKeyImage = HexStr(vchImage);

                    CKeyImageSpent ski;
                    bool fInMemPool;
                    if (GetKeyImage(&txdb, vchImage, ski, fInMemPool))
                        nInputValue = ski.nValue;

                    COwnedAnonOutput oao;
                    if (walletdb.ReadOwnedAnonOutput(vchImage, oao))
                    {
                        fOwnCoin = true;
                    } else
                    if (pwalletMain->IsCrypted())
                    {
                        // - tokens received with locked wallet won't have oao until wallet unlocked
                        //   No way to tell if locked input is owned
                        //   need vchImage

                        // TODO, closest would be to tell if it's possible for the input to be owned
                        sKeyImage = "locked?";
                    };

                } else
                {
                    if (txin.prevout.IsNull()) // coinbase
                        continue;

                    entry.push_back("ALIAS (public) in");
                    entry.push_back(fCoinBase ? "coinbase" : fCoinStake ? "coinstake" : "");

                    if (pwalletMain->IsMine(txin))
                        fOwnCoin = true;

                    CTransaction prevTx;
                    if (txdb.ReadDiskTx(txin.prevout.hash, prevTx))
                    {
                        if (txin.prevout.n < prevTx.vout.size())
                        {
                            const CTxOut &vout = prevTx.vout[txin.prevout.n];
                            nInputValue = vout.nValue;

                            CTxDestination address;
                            if (ExtractDestination(vout.scriptPubKey, address))
                                sAddr = CBitcoinAddress(address).ToString();
                        } else
                        {
                            nInputValue = 0;
                        };
                    };

                };

                if (fOwnCoin)
                    nWalletIn += nInputValue;


                entry.push_back(sAddr);
                entry.push_back(nRingSize == 0 ? "" : strprintf("%d", nRingSize));

                if (fShowKeyImage)
                    entry.push_back(sKeyImage);

                entry.push_back(fOwnCoin);
                entry.push_back(""); // spent
                entry.push_back(strprintf("%f", (double)nInputValue / (double)COIN));
                entry.push_back(""); // out

                if (fCollateAmounts)
                {
                    entry.push_back(strprintf("%f", (double)nWalletIn / (double)COIN));
                    entry.push_back(strprintf("%f", (double)nWalletOut / (double)COIN));
                };

                lines.push_back(entry);
            };

            for (uint32_t i = 0; i < pwtx->vout.size(); i++)
            {
                const CTxOut& txout = pwtx->vout[i];

                if (txout.nValue < 1) // metadata output, narration or stealth
                    continue;

                Array entry = entryTxn;


                std::string sAddr = "";
                std::string sKeyImage = "";
                bool fOwnCoin = false;
                bool fSpent = false;

                if (pwtx->nVersion == ANON_TXN_VERSION
                    && txout.IsAnonOutput())
                {
                    entry.push_back("ALIAS (private) out");
                    entry.push_back("");

                    CPubKey pkCoin    = txout.ExtractAnonPk();

                    std::vector<uint8_t> vchImage;
                    COwnedAnonOutput oao;

                    if (walletdb.ReadOwnedAnonOutputLink(pkCoin, vchImage)
                        && walletdb.ReadOwnedAnonOutput(vchImage, oao))
                    {
                        sKeyImage = HexStr(vchImage);
                        fOwnCoin = true;
                    } else
                    if (pwalletMain->IsCrypted())
                    {
                        // - tokens received with locked wallet won't have oao until wallet unlocked
                        CKeyID ckCoinId = pkCoin.GetID();

                        CLockedAnonOutput lockedAo;
                        if (walletdb.ReadLockedAnonOutput(ckCoinId, lockedAo))
                            fOwnCoin = true;

                        sKeyImage = "locked?";
                    };
                } else
                {
                    entry.push_back("ALIAS (public) out");
                    entry.push_back(fCoinBase ? "coinbase" : fCoinStake ? "coinstake" : "");


                    CTxDestination address;
                    if (ExtractDestination(txout.scriptPubKey, address))
                        sAddr = CBitcoinAddress(address).ToString();

                    if (pwalletMain->IsMine(txout))
                        fOwnCoin = true;
                };

                if (fOwnCoin)
                {
                    nWalletOut += txout.nValue;
                    fSpent = pwtx->IsSpent(i);
                };

                entry.push_back(sAddr);

                entry.push_back(""); // ring size (only for inputs)

                if (fShowKeyImage)
                    entry.push_back(sKeyImage);

                entry.push_back(fOwnCoin);
                entry.push_back(fSpent);

                entry.push_back(""); // in
                entry.push_back(ValueFromAmount(txout.nValue));

                if (fCollateAmounts)
                {
                    entry.push_back(strprintf("%f", (double)nWalletIn / (double)COIN));
                    entry.push_back(strprintf("%f", (double)nWalletOut / (double)COIN));
                };

                lines.push_back(entry);
            };
        };
        result.push_back(Pair("data", lines));
    }


    result.push_back(Pair("result", "txnreport complete."));
    return result;
}



// -- Ports of the 4.4.1 Qt wallet logic (SpectreBridge, WalletModel, AddressTableModel,
//    CoinControlDialog) for the Electron UI. Error texts are the ones 4.4.1 showed.

namespace {

enum
{
    TXT_SPEC_TO_SPEC = 0,
    TXT_SPEC_TO_ANON,
    TXT_ANON_TO_ANON,
    TXT_ANON_TO_SPEC,
};

struct RpcSendRecipient
{
    std::string address;
    std::string narration;
    int64_t amount;
    int txnTypeInd;
    int nRingSize;
};

struct AddressBookEntry
{
    std::string address;
    std::string label;
    bool fMine;
    bool fStealth;
};

} // namespace

[[noreturn]] static void ThrowSendError(const std::string& sError)
{
    throw JSONRPCError(RPC_WALLET_ERROR, sError);
}

static const char* const TX_REJECTED_TEXT = "Error: The transaction was rejected. This might happen if some of the coins in your wallet were already spent, such as if you used a copy of wallet.dat and coins were spent in the copy but not marked as spent here.";

// 4.4.1 asked the user (ThreadSafeAskFee) before committing such a fee; the caller confirms with maxfee
static bool FeeNeedsConfirmation(int64_t nFee, int64_t nMaxFee)
{
    return nFee >= nMinTxFee && nFee > nTransactionFee && nFee > nMaxFee;
}

static bool ValidateSendAddress(const std::string& sAddr)
{
    if (sAddr.length() > 75 && IsBIP32(sAddr.c_str()))
        return true;

    if (sAddr.length() > 75)
        return IsStealthAddress(sAddr);

    return CBitcoinAddress(sAddr).IsValid();
}

static std::vector<COutPoint> ParseOutPoints(const Array& inputs)
{
    // std::set: CCoinControl keeps a set, so duplicates collapse as in 4.4.1
    std::set<COutPoint> setOutPoints;
    for (const Value& input : inputs)
    {
        const Object& o = input.get_obj();

        const Value& txid_v = find_value(o, "txid");
        if (txid_v.type() != str_type)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, missing txid key");
        std::string txid = txid_v.get_str();
        if (!IsHex(txid))
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, expected hex txid");

        const Value& vout_v = find_value(o, "vout");
        if (vout_v.type() != int_type)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, missing vout key");
        int nOutput = vout_v.get_int();
        if (nOutput < 0)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, vout must be positive");

        setOutPoints.insert(COutPoint(uint256(txid), nOutput));
    };
    return std::vector<COutPoint>(setOutPoints.begin(), setOutPoints.end());
}

// WalletModel::sendCoins (its stealth branch is unreachable: stealth recipients are rejected up front)
static bool SendCoinsPublic(const std::vector<RpcSendRecipient>& recipients, const CCoinControl* coinControl, int64_t nMaxFee, int64_t& nFeeRequired, uint256& txid)
{
    int64_t total = 0;
    std::set<std::string> setAddress;

    for (const RpcSendRecipient& rcp : recipients)
    {
        if (!ValidateSendAddress(rcp.address))
            ThrowSendError("The recipient address is not valid, please recheck.");

        if (IsStealthAddress(rcp.address))
            ThrowSendError("Only ALIAS from your Private balance can be send to a stealth address.");

        setAddress.insert(rcp.address);

        if (rcp.amount <= 0)
            ThrowSendError("The amount to pay must be larger than 0.");

        total += rcp.amount;
    };

    if (recipients.size() > setAddress.size())
        ThrowSendError("Duplicate address found, can only send to each address once per send operation.");

    int64_t nBalance = 0;
    std::vector<COutput> vCoins;
    pwalletMain->AvailableCoins(vCoins, true, coinControl);
    for (const COutput& out : vCoins)
        nBalance += out.tx->vout[out.i].nValue;

    if (total > nBalance)
        ThrowSendError("The amount exceeds your balance.");

    CWalletTx wtx;
    std::vector<std::pair<CExtKeyPair, uint32_t> > vecUpdate;
    std::vector<std::pair<CScript, int64_t> > vecSend;

    for (const RpcSendRecipient& rcp : recipients)
    {
        CScript scriptPubKey;

        if (IsBIP32(rcp.address.c_str()))
        {
            CTxDestination dest = CBitcoinAddress(rcp.address).Get();
            if (dest.type() != typeid(CExtKeyPair))
                ThrowSendError("Error: Address is not an extended address.");

            CExtKeyPair ek = boost::get<CExtKeyPair>(dest);
            uint32_t nChildKey;
            if (0 != pwalletMain->ExtKeyGetDestination(ek, scriptPubKey, nChildKey))
                ThrowSendError("The recipient address is not valid, please recheck.");

            vecUpdate.push_back(std::make_pair(ek, nChildKey));
        } else
        {
            scriptPubKey.SetDestination(CBitcoinAddress(rcp.address).Get());
        };

        vecSend.push_back(std::make_pair(scriptPubKey, rcp.amount));

        if (rcp.narration.length() > 0)
        {
            if (rcp.narration.length() > 24)
                ThrowSendError("Error: Note is too long.");

            std::vector<uint8_t> vNarr(rcp.narration.begin(), rcp.narration.end());
            std::vector<uint8_t> vNDesc = {'n', 'p'};

            CScript scriptN = CScript() << OP_RETURN << vNDesc << OP_RETURN << vNarr;
            vecSend.push_back(std::make_pair(scriptN, 0));
        };
    };

    int nChangePos = -1;
    if (!pwalletMain->CreateTransaction(vecSend, wtx, nFeeRequired, nChangePos, coinControl))
    {
        if ((total + nFeeRequired) > nBalance)
            ThrowSendError(strprintf("The total exceeds your balance when the %s ALIAS transaction fee is included.", FormatMoney(nFeeRequired)));
        ThrowSendError("Error: Transaction creation failed.");
    };

    if (FeeNeedsConfirmation(nFeeRequired, nMaxFee))
        return false;

    std::map<CKeyID, CStealthAddress> mapPubStealth;
    if (!pwalletMain->CommitTransaction(wtx, &mapPubStealth))
        ThrowSendError(TX_REJECTED_TEXT);

    for (const auto& [ek, nChildKey] : vecUpdate)
        pwalletMain->ExtKeyUpdateLooseKey(ek, nChildKey, false);

    txid = wtx.GetHash();
    return true;
}

// WalletModel::sendCoinsAnon
static bool SendCoinsAnon(const std::vector<RpcSendRecipient>& recipients, const CCoinControl* coinControl, int64_t nMaxFee, int64_t& nFeeRequired, uint256& txid)
{
    if (nNodeMode != NT_FULL)
        ThrowSendError("Error: Must be in full mode to send anon.");

    if (nBestHeight < GetNumBlocksOfPeers()-1)
        ThrowSendError("Error generating transaction: Block chain must be fully synced first.");

    if (vNodes.empty())
        ThrowSendError("Error generating transaction: ALIAS is not connected!");

    int inputTypes = -1;
    int nRingSize = -1;
    int64_t nTotalOut = 0;
    for (const RpcSendRecipient& rcp : recipients)
    {
        int inputType = (rcp.txnTypeInd == TXT_ANON_TO_ANON || rcp.txnTypeInd == TXT_ANON_TO_SPEC) ? 1 : 0;

        if (inputTypes == -1)
            inputTypes = inputType;
        else
        if (inputTypes != inputType)
            ThrowSendError("Error: Input Type Error.");

        if (inputTypes == 1)
        {
            if (nRingSize == -1)
                nRingSize = rcp.nRingSize;
            else
            if (nRingSize != rcp.nRingSize)
                ThrowSendError("Error: Ring Size Error.");
        };

        if (rcp.amount <= 0)
            ThrowSendError("The amount to pay must be larger than 0.");

        nTotalOut += rcp.amount;
    };

    int64_t nBalance;
    if (inputTypes == 0)
    {
        nBalance = pwalletMain->GetBalance();
        if (nTotalOut > nBalance)
            ThrowSendError("The amount exceeds your balance.");
    } else
    {
        nBalance = pwalletMain->GetSpectreBalance();
        if (nTotalOut > nBalance)
            ThrowSendError("The amount exceeds your ALIAS balance.");
    };

    CWalletTx wtxNew;
    wtxNew.nVersion = ANON_TXN_VERSION;

    std::map<CScript, std::string> mapScriptNarr;
    std::map<CKeyID, CStealthAddress> mapPubStealth;
    std::vector<std::pair<CScript, int64_t> > vecSend;
    std::vector<std::pair<CScript, int64_t> > vecChange;

    for (const RpcSendRecipient& rcp : recipients)
    {
        CStealthAddress sxAddrTo;
        if (!sxAddrTo.SetEncoded(rcp.address))
            ThrowSendError(rcp.txnTypeInd == TXT_ANON_TO_SPEC
                ? "Error: Invalid Stealth Address. Private to public conversion requires a stealth address."
                : "Error: Invalid Stealth Address.");

        std::string sNarr = rcp.narration;
        CScript scriptNarration; // needed to match output id of narr

        if (rcp.txnTypeInd == TXT_SPEC_TO_SPEC || rcp.txnTypeInd == TXT_ANON_TO_SPEC)
        {
            if (inputTypes == 1 && !pwalletMain->IsMine(sxAddrTo))
                ThrowSendError("Transfer from Private to Public is only allowed within your account.");

            std::string sError;
            if (!pwalletMain->CreateStealthOutput(&sxAddrTo, rcp.amount, sNarr, vecSend, scriptNarration, sError))
            {
                LogPrintf("sendcoins: CreateStealthOutput failed %s.\n", sError.c_str());
                ThrowSendError("Error generating transaction: " + sError);
            };
        } else
        {
            if (inputTypes == 0 && !pwalletMain->IsMine(sxAddrTo))
                ThrowSendError("Transfer from Public to Private is only allowed within your account.");

            if (!pwalletMain->CreateAnonOutputs(&sxAddrTo, rcp.amount, sNarr, vecSend, scriptNarration, &mapPubStealth))
            {
                LogPrintf("sendcoins: CreateAnonOutputs failed.\n");
                ThrowSendError("Error generating transaction.");
            };
        };
        if (scriptNarration.size() > 0)
            mapScriptNarr[scriptNarration] = sNarr;
    };

    if (inputTypes == 0)
    {
        for (uint32_t i = 0; i < vecSend.size(); ++i)
            wtxNew.vout.push_back(CTxOut(vecSend[i].second, vecSend[i].first));

        int nChangePos = -1;
        if (!pwalletMain->CreateTransaction(vecSend, wtxNew, nFeeRequired, nChangePos, coinControl))
        {
            if ((nTotalOut + nFeeRequired) > nBalance)
                ThrowSendError(strprintf("The total exceeds your balance when the %s ALIAS transaction fee is included.", FormatMoney(nFeeRequired)));
            ThrowSendError("Error: Transaction creation failed.");
        };
    } else
    {
        std::string sError;
        if (!pwalletMain->AddAnonInputs(nRingSize == 1 ? RING_SIG_1 : RING_SIG_2, nTotalOut, nRingSize, vecSend, vecChange, wtxNew, nFeeRequired, false, sError))
        {
            if (nFeeRequired != MAX_MONEY && (nTotalOut + nFeeRequired) > nBalance)
                ThrowSendError(strprintf("The total exceeds your private ALIAS balance when the %s ALIAS transaction fee is included.", FormatMoney(nFeeRequired)));

            LogPrintf("sendcoins: AddAnonInputs failed %s.\n", sError.c_str());
            ThrowSendError("Error generating transaction: " + sError);
        };
    };

    for (const auto& [scriptNarration, sNarr] : mapScriptNarr)
    {
        std::string sError;
        if (!pwalletMain->SaveNarrationOutput(wtxNew, scriptNarration, sNarr, sError))
        {
            LogPrintf("sendcoins: %s\n", sError.c_str());
            ThrowSendError("Error generating transaction.");
        };
    };

    if (FeeNeedsConfirmation(nFeeRequired, nMaxFee))
        return false;

    if (!pwalletMain->CommitTransaction(wtxNew, &mapPubStealth))
    {
        LogPrintf("Error: The transaction was rejected.  This might happen if some of the coins in your wallet were already spent, such as if you used a copy of wallet.dat and coins were spent in the copy but not marked as spent here.\n");
        pwalletMain->UndoAnonTransaction(wtxNew, &mapPubStealth);
        ThrowSendError(TX_REJECTED_TEXT);
    };

    txid = wtxNew.GetHash();
    return true;
}

Value sendcoins(const Array& params, bool fHelp)
{
    if (fHelp || params.size() < 1 || params.size() > 3)
        throw std::runtime_error(
            "sendcoins <recipients> [coincontrol] [options]\n"
            "Sends to all recipients in one transaction, as the 4.4.1 wallet's send page did.\n"
            "<recipients> is a JSON array of {\"address\":str, \"amount\":real, \"narration\":str (optional), \"type\":int}\n"
            "  type: 0 public to public, 1 public to private, 2 private to private, 3 private to public.\n"
            "  All recipients must spend the same balance (types 0/1 or types 2/3).\n"
            "[coincontrol] is {\"inputs\":[{\"txid\":hex, \"vout\":n}, ...], \"change\":public_address (optional)}\n"
            "  and applies to public inputs only; may be null.\n"
            "[options] is {\"maxfee\":satoshi}: the fee the user already accepted (default 0).\n"
            "Returns {\"txid\":hex, \"fee\":real}, or {\"needfee\":satoshi} without sending when the fee\n"
            "is above both the configured fee and maxfee; call again with maxfee set once the user accepts."
            + HelpRequiringPassphrase());

    const Array& arrRecipients = params[0].get_array();
    if (arrRecipients.empty())
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, no recipients");

    // -- SpectreBridge::addRecipient / sendCoins checks
    std::vector<RpcSendRecipient> recipients;
    int inputTypes = -1;
    int nAnonOutputs = 0;
    for (const Value& v : arrRecipients)
    {
        const Object& o = v.get_obj();
        RpcSendRecipient rcp;

        const Value& vAddress = find_value(o, "address");
        if (vAddress.type() != str_type)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, missing address");
        rcp.address = vAddress.get_str();

        const Value& vAmount = find_value(o, "amount");
        if (vAmount.type() != real_type && vAmount.type() != int_type)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, missing amount");
        // zero and negative pass here so the 4.4.1 "must be larger than 0" check reports them
        double dAmount = vAmount.get_real();
        if (std::abs(dAmount) > (double)MAX_MONEY / COIN)
            throw JSONRPCError(RPC_TYPE_ERROR, "Invalid amount");
        rcp.amount = roundint64(dAmount * COIN);

        const Value& vNarration = find_value(o, "narration");
        if (vNarration.type() == str_type)
            rcp.narration = vNarration.get_str();
        else
        if (vNarration.type() != null_type)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, narration must be a string");

        const Value& vType = find_value(o, "type");
        if (vType.type() != int_type)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, missing type");
        rcp.txnTypeInd = vType.get_int();
        rcp.nRingSize = GetRingSizeMinMax().first;

        int inputType;
        switch (rcp.txnTypeInd)
        {
            case TXT_SPEC_TO_SPEC:
                inputType = 0;
                break;
            case TXT_SPEC_TO_ANON:
                inputType = 0;
                nAnonOutputs++;
                break;
            case TXT_ANON_TO_ANON:
                inputType = 1;
                nAnonOutputs++;
                break;
            case TXT_ANON_TO_SPEC:
                inputType = 1;
                break;
            default:
                ThrowSendError(strprintf("Unknown txn type detected %d.", rcp.txnTypeInd));
        };

        if (inputTypes == -1)
            inputTypes = inputType;
        else
        if (inputTypes != inputType)
            ThrowSendError("Input types must match for all recipients.");

        recipients.push_back(rcp);
    };

    CCoinControl coinControl;
    bool fUseCoinControl = params.size() > 1 && params[1].type() != null_type;
    if (fUseCoinControl)
    {
        const Object& oCoinControl = params[1].get_obj();

        const Value& vInputs = find_value(oCoinControl, "inputs");
        if (vInputs.type() != null_type)
        {
            // -- only outputs the 4.4.1 coin control dialog offered (WalletModel::listCoins)
            std::vector<COutput> vAvailable;
            pwalletMain->AvailableCoins(vAvailable);
            for (COutPoint& outpoint : ParseOutPoints(vInputs.get_array()))
            {
                bool fAvailable = std::any_of(vAvailable.begin(), vAvailable.end(), [&](const COutput& out)
                    { return out.tx->GetHash() == outpoint.hash && (unsigned int)out.i == outpoint.n; });
                if (!fAvailable)
                    throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Invalid parameter, coin control input not available: %s:%u", outpoint.hash.GetHex(), outpoint.n));
                coinControl.Select(outpoint);
            };
        };

        const Value& vChange = find_value(oCoinControl, "change");
        if (vChange.type() == str_type && vChange.get_str().length() > 0)
        {
            CBitcoinAddress addrChange(vChange.get_str());
            if (!addrChange.IsValid())
                ThrowSendError("The change address is not valid, please recheck.");
            coinControl.destChange = addrChange.Get();
        } else
        if (vChange.type() != null_type && vChange.type() != str_type)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, change must be a string");
    };

    int64_t nMaxFee = 0;
    if (params.size() > 2 && params[2].type() != null_type)
    {
        const Value& vMaxFee = find_value(params[2].get_obj(), "maxfee");
        if (vMaxFee.type() == int_type)
            nMaxFee = vMaxFee.get_int64();
        else
        if (vMaxFee.type() != null_type)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, maxfee must be an integer (satoshi)");
    };

    EnsureWalletIsUnlocked();

    int64_t nFee = 0;
    uint256 txid;
    bool fSent = (inputTypes == 1 || nAnonOutputs > 0)
        ? SendCoinsAnon  (recipients, fUseCoinControl ? &coinControl : nullptr, nMaxFee, nFee, txid)
        : SendCoinsPublic(recipients, fUseCoinControl ? &coinControl : nullptr, nMaxFee, nFee, txid);

    Object result;
    if (!fSent)
    {
        result.push_back(Pair("needfee", nFee));
        return result;
    };
    result.push_back(Pair("txid", txid.GetHex()));
    result.push_back(Pair("fee", ValueFromAmount(nFee)));
    return result;
}

// AddressTablePriv::refreshAddressTable
static std::vector<AddressBookEntry> ListAddressBookEntries()
{
    std::vector<AddressBookEntry> entries;

    for (const auto& [dest, label] : pwalletMain->mapAddressBook)
    {
        if (IsStealthAddressMappingLabel(label))
            continue;
        entries.push_back({CBitcoinAddress(dest).ToString(), label, IsDestMine(*pwalletMain, dest), false});
    };

    for (const CStealthAddress& sxAddr : pwalletMain->stealthAddresses)
        entries.push_back({sxAddr.Encoded(), sxAddr.label, sxAddr.scan_secret.size() > 0, true});

    for (const auto& [id, ea] : pwalletMain->mapExtAccounts)
        for (const auto& [sxId, aks] : ea->mapStealthKeys)
            entries.push_back({aks.ToStealthAddress(), aks.sLabel, true, true});

    std::stable_sort(entries.begin(), entries.end(), [](const AddressBookEntry& a, const AddressBookEntry& b)
        { return a.address < b.address; });
    return entries;
}

static const AddressBookEntry* FindAddressBookEntry(const std::vector<AddressBookEntry>& entries, const std::string& sAddress)
{
    for (const AddressBookEntry& entry : entries)
        if (entry.address == sAddress)
            return &entry;
    return nullptr;
}

// AddressTableModel::addRow, Send branch
static void AddressBookAdd(const std::string& strAddress, const std::string& strLabel)
{
    if (strAddress.length() > 75 && IsStealthAddress(strAddress))
    {
        CStealthAddress sxAddr;
        if (!sxAddr.SetEncoded(strAddress))
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid Address.");

        if (pwalletMain->HaveStealthAddress(sxAddr))
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Duplicate Address.");

        sxAddr.label = strLabel;
        pwalletMain->AddStealthAddress(sxAddr);
    } else
    {
        // a BIP32 address only goes into mapAddressBook here, as in 4.4.1
        if (!ValidateSendAddress(strAddress))
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid Address.");

        if (pwalletMain->mapAddressBook.count(CBitcoinAddress(strAddress).Get()))
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Duplicate Address.");

        pwalletMain->SetAddressBookName(CBitcoinAddress(strAddress).Get(), strLabel, NULL, true, true);
    };
}

// AddressTableModel::labelForAddress, without the "(no label)" display text
static std::string LabelForAddress(const std::vector<AddressBookEntry>& entries, const std::string& sAddress)
{
    if (sAddress.empty())
        return "";

    if (const AddressBookEntry* entry = FindAddressBookEntry(entries, sAddress))
        return entry->label;

    CStealthAddress sxAddr;
    if (pwalletMain->GetStealthAddress(sAddress, sxAddr))
        return sxAddr.label;

    std::map<CTxDestination, std::string>::const_iterator mi = pwalletMain->mapAddressBook.find(CBitcoinAddress(sAddress).Get());
    if (mi == pwalletMain->mapAddressBook.end())
        return "";

    // the entry may map to a stealth address
    if (pwalletMain->GetStealthAddress(mi->second, sxAddr))
        return sxAddr.label.empty() ? sxAddr.Encoded() : sxAddr.label;
    return mi->second;
}

Value addressbook(const Array& params, bool fHelp)
{
    std::string sMode = params.size() > 0 ? params[0].get_str() : "";
    bool fValid = (sMode == "list" && params.size() == 1)
        || (sMode == "add" && (params.size() == 2 || params.size() == 3))
        || (sMode == "label" && params.size() == 3)
        || (sMode == "delete" && params.size() == 2);

    if (fHelp || !fValid)
        throw std::runtime_error(
            "addressbook <mode> ...\n"
            "addressbook list\n"
            "  Lists all address book entries, own and foreign, public and private:\n"
            "  [{\"address\":str, \"label\":str, \"ismine\":bool, \"stealth\":bool}, ...]\n"
            "addressbook add <address> [label]\n"
            "  Adds a public, private (stealth) or BIP32 contact. Returns the address.\n"
            "addressbook label <address> <label>\n"
            "  Sets the label of an entry, own or foreign; an unknown address is added as a contact.\n"
            "addressbook delete <address>\n"
            "  Deletes a contact. Own receiving addresses cannot be deleted.");

    if (sMode == "list")
    {
        Array result;
        for (const AddressBookEntry& entry : ListAddressBookEntries())
        {
            Object o;
            o.push_back(Pair("address", entry.address));
            o.push_back(Pair("label", entry.label));
            o.push_back(Pair("ismine", entry.fMine));
            o.push_back(Pair("stealth", entry.fStealth));
            result.push_back(o);
        };
        return result;
    };

    std::string sAddress = params[1].get_str();

    if (sMode == "add")
    {
        AddressBookAdd(sAddress, params.size() > 2 ? params[2].get_str() : "");
        return sAddress;
    };

    std::vector<AddressBookEntry> entries = ListAddressBookEntries();
    const AddressBookEntry* entry = FindAddressBookEntry(entries, sAddress);

    if (sMode == "label")
    {
        // -- SpectreBridge::updateAddressLabel, then AddressTableModel::setData
        std::string sLabel = params[2].get_str();
        if (!entry)
        {
            AddressBookAdd(sAddress, sLabel);
            return Value::null;
        };

        if (entry->label == sLabel)
            return Value::null;

        if (IsStealthAddress(sAddress))
            pwalletMain->UpdateStealthAddress(sAddress, sLabel, false);
        else
            pwalletMain->SetAddressBookName(CBitcoinAddress(sAddress).Get(), sLabel);
        return Value::null;
    };

    // -- delete: AddressTableModel::removeRows
    if (!entry)
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Address not found in address book.");
    if (entry->fMine)
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Receiving addresses cannot be deleted.");

    CTxDestination destDelete;
    if (IsStealthAddress(sAddress))
    {
        CStealthAddress sxAddr;
        if (sxAddr.SetEncoded(sAddress))
            destDelete = sxAddr;
        else
            destDelete = CNoDestination();
    } else
    {
        destDelete = CBitcoinAddress(sAddress).Get();
    };
    pwalletMain->DelAddressBookName(destDelete);
    return Value::null;
}

// CoinControlDialog::getPriorityLabel
static std::string GetPriorityLabel(double dPriority)
{
    if (dPriority > 576000ULL)
    {
        if      (dPriority > 5760000000ULL) return "highest";
        else if (dPriority > 576000000ULL)  return "high";
        else if (dPriority > 57600000ULL)   return "medium-high";
        else                                return "medium";
    }
    if      (dPriority > 5760ULL) return "low-medium";
    else if (dPriority > 58ULL)   return "low";
    return "lowest";
}

// true if the output's key is known and uncompressed (180 byte input instead of 148)
static bool IsUncompressedKeyOutput(const CTxOut& txout)
{
    CTxDestination address;
    if (!ExtractDestination(txout.scriptPubKey, address))
        return false;
    CPubKey pubkey;
    CKeyID* keyid = boost::get<CKeyID>(&address);
    return keyid && pwalletMain->GetPubKey(*keyid, pubkey) && !pubkey.IsCompressed();
}

// CoinControlDialog::updateView in list mode, on WalletModel::listCoins
static Array CoinControlList()
{
    std::vector<COutput> vCoins;
    pwalletMain->AvailableCoins(vCoins);

    // grouped by wallet address or stealth address, change put in the group of its source address
    std::map<std::string, std::vector<std::pair<COutput, bool> > > mapCoins;
    for (const COutput& out : vCoins)
    {
        COutput cout = out;
        bool isChangeOutput = false;
        while (pwalletMain->IsChange(cout.tx->vout[cout.i]) && cout.tx->vin.size() > 0 && pwalletMain->IsMine(cout.tx->vin[0]))
        {
            if (!pwalletMain->mapWallet.count(cout.tx->vin[0].prevout.hash))
                break;
            cout = COutput(&pwalletMain->mapWallet[cout.tx->vin[0].prevout.hash], cout.tx->vin[0].prevout.n, 0);
            isChangeOutput = true;
        };

        CTxDestination address;
        if (!ExtractDestination(cout.tx->vout[cout.i].scriptPubKey, address))
            continue;

        std::map<CTxDestination, std::string>::const_iterator mi = pwalletMain->mapAddressBook.find(address);
        if (mi != pwalletMain->mapAddressBook.end() && IsStealthAddressMappingLabel(mi->second))
        {
            mapCoins[mi->second].push_back({out, isChangeOutput});
            continue;
        };

        mapCoins[CBitcoinAddress(address).ToString()].push_back({out, isChangeOutput});
    };

    std::vector<AddressBookEntry> entries = ListAddressBookEntries();
    Array result;
    for (const auto& [coinGroupAddress, coins] : mapCoins)
    {
        std::string sWalletAddress = coinGroupAddress;
        std::string sWalletLabel;
        bool isStealthAddress = false;

        CStealthAddress stealthAddress;
        if (pwalletMain->GetStealthAddress(sWalletAddress, stealthAddress))
        {
            isStealthAddress = true;
            sWalletAddress = stealthAddress.Encoded();
            sWalletLabel = stealthAddress.label;
        } else
            sWalletLabel = LabelForAddress(entries, sWalletAddress);

        Array outputs;
        for (const auto& [out, isChange] : coins)
        {
            const CTxOut& txout = out.tx->vout[out.i];
            int nInputSize = 148;

            std::string sAddress;
            CTxDestination outputAddress;
            if (ExtractDestination(txout.scriptPubKey, outputAddress))
            {
                sAddress = CBitcoinAddress(outputAddress).ToString();
                if (IsUncompressedKeyOutput(txout))
                    nInputSize = 180;
            };

            std::string sLabel;
            if (isChange)
                sLabel = "(change)";
            else
                sLabel = isStealthAddress ? sWalletLabel : LabelForAddress(entries, sAddress);

            double dPriority = ((double)txout.nValue / (nInputSize + 78)) * (out.nDepth+1); // 78 = 2 * 34 + 10

            Object o;
            o.push_back(Pair("txid", out.tx->GetHash().GetHex()));
            o.push_back(Pair("vout", out.i));
            o.push_back(Pair("amount", txout.nValue));
            o.push_back(Pair("address", sAddress));
            o.push_back(Pair("label", sLabel));
            o.push_back(Pair("change", isChange));
            o.push_back(Pair("date", out.tx->GetTxTime()));
            o.push_back(Pair("confirmations", out.nDepth));
            o.push_back(Pair("priority", dPriority));
            o.push_back(Pair("priority_label", GetPriorityLabel(dPriority)));
            o.push_back(Pair("immature_stake", out.tx->IsCoinStake() && out.tx->GetBlocksToMaturity() > 0 && out.tx->GetDepthInMainChain() > 0));
            outputs.push_back(o);
        };

        Object group;
        group.push_back(Pair("address", sWalletAddress));
        group.push_back(Pair("label", sWalletLabel));
        group.push_back(Pair("stealth", isStealthAddress));
        group.push_back(Pair("outputs", outputs));
        result.push_back(group);
    };
    return result;
}

// CoinControlDialog::updateLabels, on WalletModel::getOutputs
static Object CoinControlLabels(const std::vector<COutPoint>& vSelected, const std::vector<int64_t>& vPayAmounts)
{
    int64_t nPayAmount = 0;
    bool fLowOutput = false;
    CTransaction txDummy;
    for (int64_t amount : vPayAmounts)
    {
        nPayAmount += amount;

        if (amount > 0)
        {
            if (amount < CENT)
                fLowOutput = true;

            txDummy.vout.push_back(CTxOut(amount, (CScript)std::vector<unsigned char>(24, 0)));
        };
    };

    std::string sPriorityLabel;
    int64_t nAmount = 0;
    int64_t nPayFee = 0;
    int64_t nAfterFee = 0;
    int64_t nChange = 0;
    unsigned int nBytes = 0;
    unsigned int nBytesInputs = 0;
    double dPriorityInputs = 0;
    unsigned int nQuantity = 0;

    for (const COutPoint& outpoint : vSelected)
    {
        // unknown outpoints are skipped, as getOutputs did
        WalletTxMap::const_iterator mi = pwalletMain->mapWallet.find(outpoint.hash);
        if (mi == pwalletMain->mapWallet.end() || outpoint.n >= mi->second.vout.size())
            continue;
        int nDepth = mi->second.GetDepthInMainChain();
        if (nDepth < 0)
            continue;

        const CTxOut& txout = mi->second.vout[outpoint.n];
        nQuantity++;
        nAmount += txout.nValue;
        dPriorityInputs += (double)txout.nValue * (nDepth+1);
        nBytesInputs += IsUncompressedKeyOutput(txout) ? 180 : 148;
    };

    if (nQuantity > 0)
    {
        nBytes = nBytesInputs + ((vPayAmounts.size() > 0 ? vPayAmounts.size() + 1 : 2) * 34) + 10; // always assume +1 output for change here

        double dPriority = dPriorityInputs / nBytes;
        sPriorityLabel = GetPriorityLabel(dPriority);

        int64_t nFee = nTransactionFee * (1 + (int64_t)nBytes / 1000);
        int64_t nMinFee = txDummy.GetMinFee(1, GMF_SEND, nBytes);
        nPayFee = std::max(nFee, nMinFee);

        if (nPayAmount > 0)
        {
            nChange = nAmount - nPayFee - nPayAmount;

            // sub-cent change is moved to the fee
            if (nPayFee < CENT && nChange > 0 && nChange < CENT)
            {
                nPayFee = nChange;
                nChange = 0;
            };

            if (nChange == 0)
                nBytes -= 34;
        };

        nAfterFee = nAmount - nPayFee;
        if (nAfterFee < 0)
            nAfterFee = 0;
    };

    Object result;
    result.push_back(Pair("quantity", (int)nQuantity));
    result.push_back(Pair("amount", nAmount));
    result.push_back(Pair("fee", nPayFee));
    result.push_back(Pair("afterfee", nAfterFee));
    result.push_back(Pair("bytes", (int)nBytes));
    result.push_back(Pair("priority", sPriorityLabel));
    result.push_back(Pair("low", fLowOutput ? "yes" : "no")); // 4.4.1 never set its DUST flag
    result.push_back(Pair("change", nChange));
    return result;
}

Value coincontrol(const Array& params, bool fHelp)
{
    std::string sMode = params.size() > 0 ? params[0].get_str() : "";
    bool fValid = (sMode == "list" && params.size() == 1)
        || (sMode == "labels" && (params.size() == 2 || params.size() == 3));

    if (fHelp || !fValid)
        throw std::runtime_error(
            "coincontrol <mode> ...\n"
            "coincontrol list\n"
            "  Spendable public outputs grouped by wallet address, as the 4.4.1 coin control dialog showed them:\n"
            "  [{\"address\", \"label\", \"stealth\", \"outputs\":[{\"txid\", \"vout\", \"amount\" (satoshi), \"address\", \"label\",\n"
            "    \"change\", \"date\", \"confirmations\", \"priority\", \"priority_label\", \"immature_stake\"}, ...]}, ...]\n"
            "coincontrol labels <selected> [payamounts]\n"
            "  <selected> is [{\"txid\":hex, \"vout\":n}, ...], [payamounts] is [satoshi, ...].\n"
            "  Returns the coin control summary: {\"quantity\", \"amount\", \"fee\", \"afterfee\", \"bytes\",\n"
            "  \"priority\", \"low\", \"change\"} with amounts in satoshi. Unknown outputs are ignored.");

    if (sMode == "list")
        return CoinControlList();

    std::vector<int64_t> vPayAmounts;
    if (params.size() > 2)
        for (const Value& v : params[2].get_array())
            vPayAmounts.push_back(v.get_int64());

    return CoinControlLabels(ParseOutPoints(params[1].get_array()), vPayAmounts);
}
