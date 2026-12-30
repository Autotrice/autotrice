/** @file mana_qw_test.cpp
 *  @brief MANA-QW: TapsForMana triggers whose effect is `ManaReflected | ReflectProperty$ Produced` (Kinnan, Dictate of
 *         Karametra) and `ManaReflected | ReflectProperty$ Is` abilities (Mox Amber, Plaza of Heroes), with the real
 *         Forge scripts; undo restores.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C\n"},
    {"signet", "Name:Test Signet\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ W U\n"},
    {"dork", "Name:Test Dork\nManaCost:G\nTypes:Creature Elf\nPT:1/1\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"legend", "Name:Test Legend\nManaCost:1 W U\nTypes:Legendary Creature Human\nPT:2/2\n"},
    {"red", "Name:Test Red\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    {"led", "Name:Test LED\nManaCost:0\nTypes:Artifact\n"
            "A:AB$ Mana | Cost$ T Discard<0/Hand> | Produced$ Combo Any | Amount$ 3\n"},
    {"qrock", "Name:Test QRock\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T | Produced$ C\n"
              "A:AB$ Mana | Cost$ 2 Q | Produced$ Any\n"},
};

// Real Forge scripts (the cards keep their names).
const char *kReal[][2] = {
    {"k/kinnan_bonder_prodigy.txt", "Kinnan, Bonder Prodigy"},
    {"d/dictate_of_karametra.txt", "Dictate of Karametra"},
    {"m/mox_amber.txt", "Mox Amber"},
    {"p/plaza_of_heroes.txt", "Plaza of Heroes"},
    {"m/miraris_wake.txt", "Mirari's Wake"},
};

std::string makeDeck(const QStringList &extra = {})
{
    DeckList deck;
    for (const char *name : {"Test Rock", "Test Signet", "Test Dork", "Test Legend", "Test Red"}) {
        deck.addCard(name, "main");
    }
    for (const QString &name : extra) {
        deck.addCard(name, "main");
    }
    for (const auto &[path, name] : kReal) {
        deck.addCard(name, "main");
        (void)path;
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ManaTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
        for (const auto &[path, name] : kReal) {
            QFile f(folder + "/" + path);
            if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
                GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
            }
            server.library.addScript(QString("real/") + path, QString::fromUtf8(f.readAll()));
            (void)name;
        }
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true, const QStringList &extra = {})
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck(extra));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// The card's P/T after the statics are recomputed, as they are after every client command.
    QString ptOf(const Server_Card *card)
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
        return card->getPT();
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p count cards from the library into @p player's hand; returns how many moved.
    static int drawToHand(Server_Player *player, int count)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        int moved = 0;
        for (int i = 0; i < count && deck && hand && !deck->getCards().isEmpty(); ++i) {
            CardToMove move;
            move.set_card_id(0);
            GameEventStorage ges;
            if (player->moveCard(ges, deck, {&move}, hand, 0, 0) != Response::RespOk) {
                break;
            }
            ++moved;
        }
        return moved;
    }

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

TEST(ManaQwParseTest, ReflectedBonusesAndReflectIsParse)
{
    rules::CardScript nikya = rules::CardScript::parse(
        "Name:N\nTypes:Creature\nT:Mode$ TapsForMana | ValidCard$ Land | Activator$ You | Execute$ TrigMana | "
        "TriggerZones$ Battlefield | Static$ True\nSVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | "
        "ReflectProperty$ "
        "Produced | Defined$ You\n");
    auto bonuses = rules::manaBonuses(nikya.faces.first());
    ASSERT_EQ(bonuses.size(), 1);
    EXPECT_TRUE(bonuses[0].reflectProduced);
    EXPECT_TRUE(bonuses[0].unsupported.isEmpty()) << bonuses[0].unsupported.join(",").toStdString();
    // `Defined$ You` without `Activator$ You` would add to someone other than the tapper: manual.
    rules::CardScript other = rules::CardScript::parse(
        "Name:O\nTypes:Creature\nT:Mode$ TapsForMana | ValidCard$ Land | Execute$ TrigMana | Static$ True\n"
        "SVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | Defined$ You\n");
    bonuses = rules::manaBonuses(other.faces.first());
    ASSERT_EQ(bonuses.size(), 1);
    EXPECT_FALSE(bonuses[0].unsupported.isEmpty());
    // A rider (Winter's Night's untap lock) stays manual.
    rules::CardScript rider = rules::CardScript::parse(
        "Name:R\nTypes:Enchantment\nT:Mode$ TapsForMana | ValidCard$ Land | Execute$ TrigMana | Static$ True\n"
        "SVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | Defined$ TriggeredActivator "
        "| "
        "SubAbility$ DBPump\nSVar:DBPump:DB$ Pump | Defined$ TriggeredCard\n");
    bonuses = rules::manaBonuses(rider.faces.first());
    ASSERT_EQ(bonuses.size(), 1);
    EXPECT_FALSE(bonuses[0].unsupported.isEmpty());
    rules::CardScript amber = rules::CardScript::parse(
        "Name:M\nTypes:Legendary Artifact\nA:AB$ ManaReflected | Cost$ T | ColorOrType$ Color | Valid$ "
        "Creature.Legendary+YouCtrl | ReflectProperty$ Is\n");
    const auto abilities = rules::manaAbilities(amber.faces.first());
    ASSERT_EQ(abilities.size(), 1);
    EXPECT_TRUE(abilities[0].reflectIs);
    EXPECT_TRUE(abilities[0].isSupported()) << abilities[0].unsupported.join(",").toStdString();
}

// P8 tail: a `Sac<1/A;B>` cost words its alternatives with `;` like a ChangeType$ does with `,`.
TEST(ManaQwParseTest, SacrificeCostReadsSemicolonAlternatives)
{
    const rules::CardScript script = rules::CardScript::parse(
        "Name:S\nManaCost:1 B\nTypes:Creature Human Cleric\nPT:1/2\n"
        "A:AB$ Mana | Cost$ T Sac<1/Creature.Black;Creature.Artifact/black or artifact creature> | Produced$ B\n");
    const auto abilities = rules::manaAbilities(script.faces.first());
    ASSERT_EQ(abilities.size(), 1);
    EXPECT_TRUE(abilities[0].isSupported()) << abilities[0].unsupported.join(",").toStdString();
    EXPECT_EQ(abilities[0].sacValid, "Creature.Black,Creature.Artifact");
    EXPECT_TRUE(abilities[0].sacSelector.isSupported()) << abilities[0].sacSelector.unsupported.join(",").toStdString();
}

// P8 tail: `Discard<0/Hand>` discards the whole hand, with nothing to pick.
TEST(ManaQwParseTest, DiscardWholeHandIsReadWithoutAPick)
{
    const rules::CardScript script =
        rules::CardScript::parse("Name:L\nManaCost:0\nTypes:Artifact\n"
                                 "A:AB$ Mana | Cost$ T Discard<0/Hand> | Produced$ Combo Any | Amount$ 3\n");
    const auto abilities = rules::manaAbilities(script.faces.first());
    ASSERT_EQ(abilities.size(), 1);
    EXPECT_TRUE(abilities[0].isSupported()) << abilities[0].unsupported.join(",").toStdString();
    EXPECT_EQ(abilities[0].cardPick.kind, "Discard");
    EXPECT_TRUE(abilities[0].cardPick.wholeHand);
    EXPECT_EQ(abilities[0].cardPick.amount, 0);
}

// P8 tail: an unless cost may be paid by milling (Deep Spawn) or by exiling the payer's own graveyard cards.
TEST(ManaQwParseTest, UnlessCostsMillAndExileFromGrave)
{
    const rules::UnlessSpec mill =
        rules::UnlessSpec::parse(rules::ScriptAbility::parse("DB$ Sacrifice | UnlessCost$ Mill<2> | UnlessPayer$ You"));
    EXPECT_TRUE(mill.isSupported()) << mill.unsupported.join(",").toStdString();
    ASSERT_TRUE(mill.hasPart);
    EXPECT_EQ(mill.part.kind, "Mill");
    EXPECT_EQ(mill.paymentLink().api, "Mill");
    EXPECT_EQ(mill.paymentLink().param("NumCards"), "2");
    EXPECT_EQ(mill.partText(), "mill 2 card(s)");

    const rules::UnlessSpec exile = rules::UnlessSpec::parse(rules::ScriptAbility::parse(
        "DB$ Draw | ValidTgts$ Player | UnlessCost$ ExileFromGrave<1/Card> | UnlessPayer$ Targeted"));
    EXPECT_TRUE(exile.isSupported()) << exile.unsupported.join(",").toStdString();
    ASSERT_TRUE(exile.hasPart);
    EXPECT_EQ(exile.part.kind, "ExileFromGrave");
}

// P8 tail: Activator$ You.Active / Player.!Active are read (Professor Hojo, Defense Grid).
TEST(ManaQwParseTest, CostModifierReadsActivePlayerActivators)
{
    const rules::CostModifier hojo = rules::CostModifier::parse(rules::ScriptAbility::parse(
        "Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Activated.YouCtrl | ValidTarget$ Creature.YouCtrl | "
        "Type$ Ability | Activator$ You.Active | Amount$ 2"));
    EXPECT_EQ(hojo.activator, rules::CostModifier::Activator::YouActive);
    const rules::CostModifier grid = rules::CostModifier::parse(
        rules::ScriptAbility::parse("Mode$ RaiseCost | Activator$ Player.!Active | Type$ Spell | Amount$ 3"));
    EXPECT_EQ(grid.activator, rules::CostModifier::Activator::NotActive);
}

/// Kinnan: tapping a nonland permanent for mana adds one more of that type (colourless counts); lands get nothing.
TEST_F(ManaTest, KinnanAddsOneMoreOfTheTypeANonlandPermanentProducedAndUndoRestores)
{
    startGame();
    put(players[0], "Kinnan, Bonder Prodigy");
    Server_Card *rock = put(players[0], "Test Rock");
    Server_Card *dork = put(players[0], "Test Dork");
    dork->setSummoningSick(false);
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], rock, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 2);
    ASSERT_EQ(tap(players[0], dork, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2);
    ASSERT_EQ(tap(players[0], forest, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 3); // a land: no bonus
    EXPECT_EQ(totalPool(players[0]), 5);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk); // forest
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk); // dork with its bonus
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_FALSE(dork->getTapped());
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk); // rock with its bonus
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(rock->getTapped());
    // The opponent's taps get nothing from my Kinnan (Activator$ You).
    Server_Card *theirRock = put(players[1], "Test Rock");
    ASSERT_EQ(tap(players[1], theirRock, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[1], "x"), 1);
}

/// Two kinds produced at once: the player picks which one the bonus copies, so the tap is left to them.
TEST_F(ManaTest, KinnanWithTwoKindsProducedAsksWhichTypeThenAddsIt)
{
    startGame();
    put(players[0], "Kinnan, Bonder Prodigy");
    Server_Card *signet = put(players[0], "Test Signet");
    GameEventStorage ges;
    const Tapped asked = tap(players[0], signet, ges);
    EXPECT_EQ(asked.code, Response::RespOk);
    EXPECT_TRUE(asked.response.needs_choice());
    ASSERT_EQ(asked.response.options_size(), 2);
    EXPECT_EQ(asked.response.options(0), "W");
    EXPECT_EQ(asked.response.options(1), "U");
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(signet->getTapped());
    // A letter the tap did not produce is refused.
    EXPECT_NE(tap(players[0], signet, ges, 0, {"G"}).code, Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    // The pick adds one more of that type: W U plus the chosen U.
    EXPECT_EQ(tap(players[0], signet, ges, 0, {"U"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(pool(players[0], "u"), 2);
    EXPECT_EQ(totalPool(players[0]), 3);
    EXPECT_TRUE(signet->getTapped());

    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(signet->getTapped());
}

/// Dictate of Karametra: whichever player taps a land adds one more of what it produced, into their own pool.
TEST_F(ManaTest, DictateOfKarametraDoublesEveryPlayersLandsAndUndoRestores)
{
    startGame();
    put(players[0], "Dictate of Karametra");
    Server_Card *mine = put(players[0], "Forest");
    Server_Card *theirs = put(players[1], "Forest");
    Server_Card *dork = put(players[1], "Test Dork");
    dork->setSummoningSick(false);
    GameEventStorage ges;
    ASSERT_EQ(tap(players[1], theirs, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 2);
    EXPECT_EQ(totalPool(players[0]), 0);
    ASSERT_EQ(tap(players[1], dork, ges).code, Response::RespOk); // not a land
    EXPECT_EQ(pool(players[1], "g"), 3);
    ASSERT_EQ(tap(players[0], mine, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[1], undo), Response::RespOk);
    EXPECT_EQ(undoMana(players[1], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[1]), 0);
    EXPECT_FALSE(theirs->getTapped());
}

/// Mox Amber: one mana of a colour among my legendary creatures; Mox Amber itself and others' legends do not count.
TEST_F(ManaTest, MoxAmberOffersTheColoursOfMyLegendsAndUndoRestores)
{
    startGame();
    Server_Card *mox = put(players[0], "Mox Amber");
    put(players[1], "Test Legend"); // not mine
    GameEventStorage ges;
    EXPECT_NE(tap(players[0], mox, ges).code, Response::RespOk);
    EXPECT_FALSE(mox->getTapped());
    put(players[0], "Test Legend"); // white and blue
    put(players[0], "Test Red");    // not legendary
    const Tapped asked = tap(players[0], mox, ges);
    ASSERT_EQ(asked.code, Response::RespOk);
    EXPECT_TRUE(asked.response.needs_choice());
    EXPECT_EQ(asked.response.options_size(), 2);
    EXPECT_EQ(totalPool(players[0]), 0);
    ASSERT_EQ(tap(players[0], mox, ges, 0, {"U"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(totalPool(players[0]), 1);
    EXPECT_TRUE(mox->getTapped());
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(mox->getTapped());
}

/// Plaza of Heroes' third ability (index 2): a colour among my legendary permanents.
TEST_F(ManaTest, PlazaOfHeroesReflectsMyLegendaryPermanents)
{
    startGame();
    Server_Card *plaza = put(players[0], "Plaza of Heroes");
    put(players[0], "Test Legend");
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], plaza, ges, 2, {"W"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(totalPool(players[0]), 1);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(plaza->getTapped());
}

/// Lion's Eye Diamond: `T Discard<0/Hand>` discards the whole hand for three mana of one colour; undo gives it back.
TEST_F(ManaTest, LionEyeDiamondDiscardsTheWholeHandAndUndoRestoresIt)
{
    startGame(true, {"Test LED"});
    Server_Card *led = put(players[0], "Test LED");
    ASSERT_EQ(drawToHand(players[0], 2), 2);
    Server_CardZone *hand = zone(players[0], ZoneNames::HAND);
    const int handBefore = hand ? int(hand->getCards().size()) : 0;
    ASSERT_GT(handBefore, 0);
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], led, ges, 0, {"R"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 3);
    EXPECT_EQ(hand->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), handBefore);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_EQ(hand->getCards().size(), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

/// Pili-Pala shape: a `Q` cost untaps the source instead of tapping it, and undo taps it again.
TEST_F(ManaTest, UntapSymbolCostUntapsTheSourceAndUndoRetaps)
{
    startGame(true, {"Test QRock"});
    Server_Card *qrock = put(players[0], "Test QRock");
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], qrock, ges, 0).code, Response::RespOk); // {T}: one colourless
    ASSERT_TRUE(qrock->getTapped());
    ASSERT_EQ(tap(players[0], forest, ges).code, Response::RespOk);          // one green
    ASSERT_EQ(tap(players[0], qrock, ges, 1, {"R"}).code, Response::RespOk); // {2}, {Q}: pays both, untaps
    EXPECT_FALSE(qrock->getTapped());
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(totalPool(players[0]), 1);
    // An untapped permanent can't pay {Q}.
    EXPECT_NE(tap(players[0], qrock, ges, 1, {"R"}).code, Response::RespOk);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_TRUE(qrock->getTapped());
    EXPECT_EQ(totalPool(players[0]), 2);
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk); // forest
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk); // the {T} activation
    EXPECT_FALSE(qrock->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
}

class ManaBonusPickTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    static std::string makeSyntheticDeck()
    {
        DeckList deck;
        for (const char *name : {"Test DualRock", "Test ChoiceRock", "Test BonusEnhancer", "Test BonusEnhancer"}) {
            deck.addCard(name, "main");
        }
        for (int i = 0; i < 12; ++i) {
            deck.addCard("Test Bear", "main");
        }
        return deck.writeToString_Native().toStdString();
    }

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("dualrock", "Name:Test DualRock\nManaCost:2\nTypes:Artifact\n"
                                             "A:AB$ Mana | Cost$ T | Produced$ W U\n");
        server.library.addScript("choicerock", "Name:Test ChoiceRock\nManaCost:3\nTypes:Artifact\n"
                                               "A:AB$ Mana | Cost$ T PayLife<1> | Produced$ Combo W U | Amount$ 2\n");
        server.library.addScript(
            "bonusenhancer",
            "Name:Test BonusEnhancer\nManaCost:2\nTypes:Artifact Creature\nPT:1/2\n"
            "T:Mode$ TapsForMana | ValidCard$ Permanent.nonLand+YouCtrl | Activator$ You | Execute$ TrigMana | "
            "Static$ True\n"
            "SVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | Defined$ "
            "TriggeredActivator\n");
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 2,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeSyntheticDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = player->getZones().value(from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = player->getZones().value(ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, player->getZones().value(from), {&move},
                                               player->getZones().value(ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : player->getZones().value(ZoneNames::TABLE)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
    };

    static Tapped
    tap(Server_Player *player, const Server_Card *card, GameEventStorage &ges, const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }
};

TEST_F(ManaBonusPickTest, FixedDualRockChoiceRockBonusPrefixAndMultipleBonusesWithUndo)
{
    startGame();
    put(players[0], "Test BonusEnhancer");
    Server_Card *dual = put(players[0], "Test DualRock");
    Server_Card *choiceRock = put(players[0], "Test ChoiceRock");
    GameEventStorage ges;

    // 1) Fixed 2-kind rock (W U): asks W/U, rejects G, adds 3 mana, and undoes cleanly.
    const Tapped askedDual = tap(players[0], dual, ges);
    ASSERT_EQ(askedDual.code, Response::RespOk);
    ASSERT_TRUE(askedDual.response.needs_choice());
    ASSERT_EQ(askedDual.response.options_size(), 2);
    EXPECT_EQ(askedDual.response.options(0), "W");
    EXPECT_EQ(askedDual.response.options(1), "U");
    EXPECT_EQ(askedDual.response.amount(), 1);
    EXPECT_NE(tap(players[0], dual, ges, {"G"}).code, Response::RespOk);
    ASSERT_EQ(tap(players[0], dual, ges, {"U"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(pool(players[0], "u"), 2);
    EXPECT_TRUE(dual->getTapped());
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(dual->getTapped());

    // 2) Choice rock (Amount$ 2 | Produced$ Combo W U | PayLife<1>): ability choice first, then bonus:X prompt with
    // lifeCost.
    const Tapped askedAbility = tap(players[0], choiceRock, ges);
    ASSERT_EQ(askedAbility.code, Response::RespOk);
    ASSERT_TRUE(askedAbility.response.needs_choice());
    EXPECT_EQ(askedAbility.response.amount(), 2);

    const Tapped askedBonus = tap(players[0], choiceRock, ges, {"W", "U"});
    ASSERT_EQ(askedBonus.code, Response::RespOk);
    ASSERT_TRUE(askedBonus.response.needs_choice());
    EXPECT_EQ(askedBonus.response.amount(), 1);
    ASSERT_EQ(askedBonus.response.options_size(), 2);
    EXPECT_EQ(askedBonus.response.options(0), "bonus:W");
    EXPECT_EQ(askedBonus.response.options(1), "bonus:U");
    ASSERT_EQ(askedBonus.response.detailed_options_size(), 2);
    EXPECT_EQ(askedBonus.response.detailed_options(0).life_cost(), 1);
    EXPECT_EQ(askedBonus.response.detailed_options(0).mana(), "bonus:W");

    ASSERT_EQ(tap(players[0], choiceRock, ges, {"W", "U", "bonus:W"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 2);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(choiceRock->getTapped());

    // 3) Two reflected bonus enhancers on board: batched amount=2, picks {"W", "U"} give W=2, U=2 and undo.
    put(players[0], "Test BonusEnhancer");
    const Tapped askedTwo = tap(players[0], dual, ges);
    ASSERT_EQ(askedTwo.code, Response::RespOk);
    ASSERT_TRUE(askedTwo.response.needs_choice());
    EXPECT_EQ(askedTwo.response.amount(), 2);
    ASSERT_EQ(tap(players[0], dual, ges, {"W", "U"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 2);
    EXPECT_EQ(pool(players[0], "u"), 2);
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(dual->getTapped());
}
} // namespace

/// cockatrice-commander#1212: Mirari's Wake adds one more of what my land produced, only for my own lands.
TEST_F(ManaTest, MirarisWakeDoublesOnlyMyLandsAndUndoRestores)
{
    startGame();
    put(players[0], "Mirari's Wake");
    Server_Card *mine = put(players[0], "Forest");
    Server_Card *theirs = put(players[1], "Forest");
    Server_Card *dork = put(players[0], "Test Dork");
    dork->setSummoningSick(false);
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], mine, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2);
    ASSERT_EQ(tap(players[0], dork, ges).code, Response::RespOk); // not a land
    EXPECT_EQ(pool(players[0], "g"), 3);
    ASSERT_EQ(tap(players[1], theirs, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 1);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(mine->getTapped());
}
