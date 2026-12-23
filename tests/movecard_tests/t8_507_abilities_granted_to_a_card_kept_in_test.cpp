/** @file t8_507_abilities_granted_to_a_card_kept_in_test.cpp
 *  @brief t8-507: a card kept in exile keeps the trigger or activated ability an Animate granted it until it next
 *         changes zones. The granted trigger's controller is the card's owner, a face-down card gets nothing, and
 *         undo takes the grant back. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

// The two grants under test. Each exiles a creature (remembering it) and then animates the exiled card:
// one gives it a trigger that watches from exile, the other an activated ability usable from exile.
const char *kScripts[][2] = {
    {"grant", "Name:Test Exile Grant\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
              "RememberChanged$ True | SubAbility$ DBAnimate\n"
              "SVar:DBAnimate:DB$ Animate | Defined$ Remembered | Triggers$ UpkeepTrig | Duration$ Permanent\n"
              "SVar:UpkeepTrig:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Exile | Execute$ "
              "TrigGain | TriggerDescription$ At the beginning of your upkeep, you gain 1 life.\n"
              "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"act", "Name:Test Exile Act\nManaCost:1 U\nTypes:Sorcery\n"
            "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
            "RememberChanged$ True | SubAbility$ DBAnimate\n"
            "SVar:DBAnimate:DB$ Animate | Defined$ Remembered | Abilities$ ABGain | Duration$ Permanent\n"
            "SVar:ABGain:AB$ GainLife | Cost$ 1 | ActivationZone$ Exile | LifeAmount$ 2 | SpellDescription$ "
            "Gain 2 life.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Exile Grant", "main");
        deck.addCard("Test Exile Act", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_507Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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
    }

    /// Moves the first card called @p name from @p player's library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p card from one zone of its holder to another, as a client command.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer arrowRc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, arrowRc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer resolveRc(0);
        return player->cmdResolveCard(cmd, resolveRc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer undoRc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, undoRc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static void setPool(Server_Player *player, const char *name, int value)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == QLatin1String(name)) {
                EXPECT_TRUE(c->setCount(value) || c->getCount() == value);
                return;
            }
        }
        ADD_FAILURE() << "no counter " << name;
    }
};

/// Resolves the grant spell on @p subject and returns the exiled card (the subject itself).
TEST_F(T8_507Test, GrantedTriggerOnAnExiledCardIsOfferedToItsOwnerAndResolves)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Exile Grant", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE));
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    // The buff is held by the owner of the exiled card (the exile zone's player), not by the Animate's caster.
    EXPECT_EQ(game->getEotBuffs().first().targetPlayerId, players[1]->getPlayerId());
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, bear->getId());
    // The buff records the exiled card's zone-change count: it is keyed to the card itself, not to a stale
    // battlefield object.
    EXPECT_EQ(game->getEotBuffs().first().keptOnZoneChanges, bear->getZoneChanges());
    game->recomputeStatics(ges);
    ASSERT_EQ(game->getEotBuffs().size(), 1) << "a card kept in exile keeps the buff";

    // Only the owner's upkeep offers the granted trigger.
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(1); // upkeep
    EXPECT_TRUE(offers(players[0]).isEmpty());
    const QList<Server_Card *> mine = offers(players[1]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Exile Grant");
    EXPECT_EQ(mine[0]->getOfferedTriggerSource(), bear);

    const int before = players[1]->getLifeTotal();
    GameEventStorage done;
    ASSERT_EQ(resolve(players[1], mine[0], done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), before + 1);
}

TEST_F(T8_507Test, GrantedTriggerEndsWhenTheCardLeavesExile)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Exile Grant", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE));
    ASSERT_EQ(game->getEotBuffs().size(), 1);

    // Cast it: the card leaves exile for the stack, and the buff goes with the zone change.
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::EXILE, ZoneNames::STACK), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty()) << "the buff ends when the card next changes zones";
    game->setActivePhase(1); // upkeep
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(T8_507Test, GrantedActivatedAbilityOnAnExiledCardIsOfferedAndActivates)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Exile Act", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE));
    game->recomputeStatics(ges);
    ASSERT_EQ(game->getEotBuffs().size(), 1) << "a card kept in exile keeps the buff";
    const QList<GrantedActivatedAbility> granted = grantedAbilitiesOf(game, server.library, bear);
    ASSERT_EQ(granted.size(), 1);
    EXPECT_EQ(granted[0].svar, "ABGain");

    setPool(players[0], "x", 1); // Cost$ 1
    Command_ActivateAbility cmd;
    cmd.set_card_id(bear->getId());
    cmd.set_zone(ZoneNames::EXILE);
    cmd.set_ability_key(granted[0].key.toStdString());
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, done), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedAbility() && card->getOfferedTriggerSource() == bear) {
            token = card;
        }
    }
    ASSERT_NE(token, nullptr);
    const int before = players[0]->getLifeTotal();
    GameEventStorage resolved;
    ASSERT_EQ(resolve(players[0], token, resolved), Response::RespOk) << refusalOf(resolved).toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), before + 2);
}

TEST_F(T8_507Test, GrantedActivatedAbilityIsRefusedAfterTheCardLeavesExile)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Exile Act", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const QList<GrantedActivatedAbility> granted = grantedAbilitiesOf(game, server.library, bear);
    ASSERT_EQ(granted.size(), 1);

    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::EXILE, ZoneNames::HAND), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(grantedAbilitiesOf(game, server.library, bear).isEmpty());

    Command_ActivateAbility cmd;
    cmd.set_card_id(bear->getId());
    cmd.set_zone(ZoneNames::HAND);
    cmd.set_ability_key(granted[0].key.toStdString());
    GameEventStorage done;
    EXPECT_NE(players[0]->cmdActivateAbility(cmd, rc, done), Response::RespOk);
}

TEST_F(T8_507Test, UndoRemovesTheGrant)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Exile Act", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(grantedAbilitiesOf(game, server.library, bear).size(), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(grantedAbilitiesOf(game, server.library, bear).isEmpty());
}

// --- rules level: the spec reads an exile watcher and a from-exile activation ---

TEST(T8_507Support, AnimateGrantingATriggerThatWatchesFromExileIsSupported)
{
    QMap<QString, QString> svars;
    svars.insert(QStringLiteral("Upkeep"),
                 QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Exile | Execute$ "
                                "Gain"));
    svars.insert(QStringLiteral("Gain"), QStringLiteral("DB$ GainLife | LifeAmount$ 1"));
    const QStringList reasons =
        rules::checkAbilityLink(rules::ScriptAbility::parse(
                                    QStringLiteral("DB$ Animate | Defined$ Self | Triggers$ Upkeep | Duration$ "
                                                   "Permanent")),
                                false, &svars);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T8_507Support, AnimateGrantingAnAbilityUsableFromExileIsSupported)
{
    QMap<QString, QString> svars;
    svars.insert(QStringLiteral("Act"),
                 QStringLiteral("AB$ GainLife | Cost$ 1 | ActivationZone$ Exile | LifeAmount$ 2"));
    const QStringList reasons =
        rules::checkAbilityLink(rules::ScriptAbility::parse(
                                    QStringLiteral("DB$ Animate | Defined$ Self | Abilities$ Act | Duration$ "
                                                   "Permanent")),
                                false, &svars);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
    // A zone the server can never activate from still refuses.
    svars.insert(QStringLiteral("Act"), QStringLiteral("AB$ GainLife | Cost$ 1 | ActivationZone$ Library"));
    const QStringList bad =
        rules::checkAbilityLink(rules::ScriptAbility::parse(
                                    QStringLiteral("DB$ Animate | Defined$ Self | Abilities$ Act | Duration$ "
                                                   "Permanent")),
                                false, &svars);
    EXPECT_TRUE(bad.contains(QStringLiteral("grants:Abilities.restricted"))) << bad.join(',').toStdString();
}

} // namespace
