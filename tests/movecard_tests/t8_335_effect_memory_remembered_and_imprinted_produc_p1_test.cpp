/** @file t8_335_effect_memory_remembered_and_imprinted_produc_p1_test.cpp
 *  @brief Effect memory: Remembered and Imprinted producer and value forms (part 3, part 1): a copy that remembers
 *         its new card, and an Effect that watches its own source through ForgetOnMoved$.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    refusals.append(QString::fromStdString(notice.reason()));
                }
            }
        }
    }
    QStringList refusals;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // Stalked Researcher / Grell Philosopher: an Effect whose static reads its own source (Card.EffectSource) and
    // which forgets itself when that source leaves the battlefield.
    {"anchor", "Name:Test Anchor\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\nT:Mode$ Phase | Phase$ Upkeep | "
               "ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ DBEffect | TriggerDescription$ At the "
               "beginning of your upkeep, you can't be blocked by more than one creature this turn.\n"
               "SVar:DBEffect:DB$ Effect | StaticAbilities$ Limited | ForgetOnMoved$ Battlefield\n"
               "SVar:Limited:Mode$ MinMaxBlocker | ValidCard$ Card.EffectSource | Max$ 1\n"},
    // Mizzix, Replica Rider / Nalfeshnee / Spider-Verse: a cast trigger copies the spell and remembers the copy, and
    // the next link names it as a remembered card.
    {"echo", "Name:Test Echo\nManaCost:2 U\nTypes:Enchantment\nT:Mode$ SpellCast | ValidCard$ Instant,Sorcery | "
             "ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigCopy | TriggerDescription$ "
             "Whenever you cast an instant or sorcery spell, copy it. If you do, the copy gains haste.\n"
             "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | RememberNewCard$ True | "
             "SubAbility$ DBAnimate\n"
             "SVar:DBAnimate:DB$ Animate | Defined$ Remembered | ConditionDefined$ Remembered | "
             "ConditionPresent$ Card | Keywords$ Haste | Duration$ Permanent\n"},
    {"echoall", "Name:Test Echo All\nManaCost:2 U\nTypes:Enchantment\nT:Mode$ SpellCast | ValidCard$ Instant,Sorcery "
                "| ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigCopy | TriggerDescription$ "
                "Whenever you cast an instant or sorcery spell, copy it twice. If you do, the copies gain haste.\n"
                "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Amount$ 2 | RememberCopies$ "
                "True | SubAbility$ DBAnimate\n"
                "SVar:DBAnimate:DB$ Animate | Defined$ Remembered | ConditionDefined$ Remembered | "
                "ConditionPresent$ Card | Keywords$ Haste | Duration$ Permanent\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Anchor", "Test Anchor", "Test Echo", "Test Echo", "Test Echo All", "Test Echo All",
                             "Test Bolt", "Test Bolt", "Test Bolt", "Test Bolt", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8335EffectMemoryRememberedAndImprintedProducP1Test : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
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

    void startGame()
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
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(from == ZoneNames::DECK ? index : cards[index]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                          Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from,
                                          const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(static_cast<Server_Game *>(player->getGame()));
        return response;
    }

    static Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(static_cast<Server_Game *>(player->getGame()));
        return response;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static QList<Server_Card *> copiesOn(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// The reasons the chain check gives a one-link face (`A:` line plus SVars).
    static QStringList chainReasons(const QString &link, const QString &svars = {})
    {
        const QString text =
            QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + link + QLatin1Char('\n') + svars;
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("no-ability")};
    }
};

// ForgetOnMoved$ with nothing remembered watches the card its lines read as EffectSource, like ExileOnMoved$.
TEST_F(T8335EffectMemoryRememberedAndImprintedProducP1Test, ForgetOnMovedWatchesTheEffectSource)
{
    const QStringList reasons =
        chainReasons(QStringLiteral("SP$ Effect | StaticAbilities$ Limited | ForgetOnMoved$ Battlefield"),
                     QStringLiteral("SVar:Limited:Mode$ MinMaxBlocker | ValidCard$ Card.EffectSource | Max$ 1"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:Effect.ForgetOnMoved.nothing-remembered")))
        << reasons.join(',').toStdString();
}

// Without a remembered object and without EffectSource / ChosenCard in its lines there is nothing to watch.
TEST_F(T8335EffectMemoryRememberedAndImprintedProducP1Test, ForgetOnMovedWithoutAnObjectStaysManual)
{
    const QStringList reasons =
        chainReasons(QStringLiteral("SP$ Effect | StaticAbilities$ Limited | ForgetOnMoved$ Battlefield"),
                     QStringLiteral("SVar:Limited:Mode$ MinMaxBlocker | ValidCard$ Creature | Max$ 1"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Effect.ForgetOnMoved.nothing-remembered")))
        << reasons.join(',').toStdString();
}

// The effect ends when its source leaves the zone ForgetOnMoved names.
TEST_F(T8335EffectMemoryRememberedAndImprintedProducP1Test, ForgetOnMovedSourceEndsTheEffect)
{
    startGame();
    Server_Card *anchor = put(players[0], "Test Anchor", ZoneNames::TABLE);
    ASSERT_NE(anchor, nullptr);
    game->setActivePhase(1);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    // The source watch is the same one ExileOnMoved uses, and the remembered-set forget is off.
    EXPECT_TRUE(game->getEffectStatics()[0].exileOnMovedSource);
    EXPECT_FALSE(game->getEffectStatics()[0].forgetOnMoved);
    // The source is still on the battlefield: the effect stays.
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    // It leaves: the effect ends.
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(anchor->getId());
    GameEventStorage ges3;
    ASSERT_EQ(players[0]->moveCard(ges3, table, {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    game->recomputeStatics(ges3);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

// RememberNewCard$ is a memory producer the shared reader accepts, and a value other than True/False stays manual.
TEST_F(T8335EffectMemoryRememberedAndImprintedProducP1Test, CopySpellRememberingItsNewCardIsSupported)
{
    const QStringList reasons =
        chainReasons(QStringLiteral("SP$ CopySpellAbility | Defined$ TriggeredSpellAbility | RememberNewCard$ True"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:CopySpellAbility.RememberNewCard")))
        << reasons.join(',').toStdString();
    const QStringList bad = chainReasons(
        QStringLiteral("SP$ CopySpellAbility | Defined$ TriggeredSpellAbility | RememberNewCard$ Sometimes"));
    EXPECT_TRUE(bad.contains(QStringLiteral("value:CopySpellAbility.RememberNewCard")))
        << bad.join(',').toStdString();
}

// RememberCopies$ is the same producer for every copy the link makes.
TEST_F(T8335EffectMemoryRememberedAndImprintedProducP1Test, CopySpellRememberingItsCopiesIsSupported)
{
    const QStringList reasons = chainReasons(
        QStringLiteral("SP$ CopySpellAbility | Defined$ TriggeredSpellAbility | RememberCopies$ True"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:CopySpellAbility.RememberCopies")))
        << reasons.join(',').toStdString();
}

// The copy is remembered: the next link of the chain names it as a remembered card.
TEST_F(T8335EffectMemoryRememberedAndImprintedProducP1Test, ACopyIsRememberedForTheNextLink)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Echo", ZoneNames::TABLE), nullptr);
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_NE(bolt, nullptr);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const Response::ResponseCode response = resolveCmd(players[0], offers(players[0]).first());
    EXPECT_EQ(response, Response::RespOk) << uis[0]->refusals.join(QStringLiteral("; ")).toStdString();
    EXPECT_EQ(copiesOn(players[0]).size(), 1);
}

// RememberCopies$ files every copy of an Amount$ 2 link in the same remembered set.
TEST_F(T8335EffectMemoryRememberedAndImprintedProducP1Test, EveryCopyIsRemembered)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Echo All", ZoneNames::TABLE), nullptr);
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_NE(bolt, nullptr);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const Response::ResponseCode response = resolveCmd(players[0], offers(players[0]).first());
    EXPECT_EQ(response, Response::RespOk) << uis[0]->refusals.join(QStringLiteral("; ")).toStdString();
    EXPECT_EQ(copiesOn(players[0]).size(), 2);
}
} // namespace
