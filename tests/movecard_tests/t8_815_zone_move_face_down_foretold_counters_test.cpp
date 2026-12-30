/** @file t8_815_zone_move_face_down_foretold_counters_test.cpp
 *  @brief T8-815: a chosen card leaving exile with a `StaticEffect$` (Ashiok, Nightmare Weaver) and
 *         `DefinedPlayer$ Player.HasCardsInExile_Card.ExiledWithSource_GE1` on a Manifest (Unidentified Hovership).
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"exilechosen",
     "Name:Test Exile Chosen\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChooseCard | Defined$ You | Choices$ Creature.YouOwn | ChoiceZone$ Exile | Mandatory$ True | "
     "SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Exile | Destination$ Battlefield | "
     "GainControl$ True | StaticEffect$ Animate\n"
     "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Nightmare\n"},
    {"exilehost",
     "Name:Test Exile Host\nManaCost:1\nTypes:Artifact\n"
     "A:AB$ ChangeZone | Cost$ 0 | Hidden$ True | ChangeType$ Creature | ChangeNum$ 1 | Origin$ Graveyard | "
     "Destination$ Exile\n"
     "A:AB$ Manifest | Cost$ 0 | DefinedPlayer$ Player.HasCardsInExile_Card.ExiledWithSource_GE1\n"},
};

/// The real script, read from the Forge cardsfolder (skipped when FORGE_CARDSFOLDER is not set).
QString realScript(const QString &relative)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + QLatin1Char('/') + relative);
    return !folder.isEmpty() && file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll())
                                                                                 : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Exile Chosen", "Test Exile Host"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_815Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 3; ++i) {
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
                          .maxPlayers = 3,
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
        for (int i = 0; i < 3; ++i) {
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

    /// Moves the first card called @p name from the library to @p zone.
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode
    arrowToPlayer(Server_Player *player, const Server_Card *spell, const Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    /// Casts @p spell (no target) and answers its card pick, if one is asked, with @p choice.
    Response::ResponseCode castPicking(Server_Player *caster, const QString &spell, const Server_Card *choice)
    {
        return resolvePicking(caster, put(caster, spell, ZoneNames::STACK), choice);
    }

    /// Activates the first ability of @p permanent and resolves it like castPicking.
    Response::ResponseCode
    activatePicking(Server_Player *caster, Server_Card *permanent, const Server_Card *choice, int index = 0)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(permanent->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage activated;
        EXPECT_EQ(caster->cmdActivateAbility(cmd, rc, activated), Response::RespOk);
        return resolvePicking(caster, caster->getZones().value(ZoneNames::STACK)->getCards().last(), choice);
    }

    /// Resolves @p onStack and answers its card pick, if one is asked, with @p choice.
    Response::ResponseCode resolvePicking(Server_Player *caster, Server_Card *onStack, const Server_Card *choice)
    {
        Command_ResolveCard resolveCmd;
        resolveCmd.set_card_id(onStack->getId());
        ResponseContainer resolveRc(0);
        GameEventStorage resolved;
        const Response::ResponseCode code = caster->cmdResolveCard(resolveCmd, resolveRc, resolved);
        const PendingResolve *pending = game->getPendingResolve();
        if (code != Response::RespOk) {
            for (const auto *item : resolved.getGameEventList()) {
                if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
                    ADD_FAILURE() << item->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason();
                }
            }
        }
        if (code != Response::RespOk || !pending) {
            return code;
        }
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].cardId == choice->getId()) {
                Command_PromptResponse cmd;
                cmd.set_prompt_id(pending->promptId);
                cmd.add_option(unsigned(i));
                ResponseContainer rc(0);
                GameEventStorage ges;
                const Response::ResponseCode answered = caster->cmdPromptResponse(cmd, rc, ges);
                EXPECT_EQ(answered, Response::RespOk) << "answer";
                return answered;
            }
        }
        ADD_FAILURE() << "no option for " << choice->getName().toStdString();
        return Response::RespContextError;
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

} // namespace

namespace
{
QStringList realReasons(const char *relative)
{
    const QString text = realScript(QString::fromLatin1(relative));
    QStringList all;
    if (text.isEmpty()) {
        return {QStringLiteral("NOFILE")};
    }
    for (const rules::CardFace &face : rules::CardScript::parse(text).faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        all += support.vetoReasons;
        for (const rules::AbilitySupport &each : support.abilities) {
            all += each.reasons;
        }
    }
    return all;
}
} // namespace

TEST_F(T8_815Test, TheRealCardsHaveNoReasonLeft)
{
    if (realScript(QStringLiteral("a/ashiok_nightmare_weaver.txt")).isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    EXPECT_EQ(realReasons("a/ashiok_nightmare_weaver.txt"), QStringList{});
    EXPECT_EQ(realReasons("u/unidentified_hovership.txt"), QStringList{});
}

TEST_F(T8_815Test, OnlyTheUntargetedNamedExileFormIsRead)
{
    const auto reasons = [](const char *line) {
        const QString text =
            QStringLiteral("Name:T\nManaCost:2\nTypes:Sorcery\nA:") + QString::fromLatin1(line) +
            QStringLiteral("\nSVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Nightmare\n");
        QStringList all;
        for (const auto &each : rules::checkSupport(rules::CardScript::parse(text).faces[0]).abilities) {
            all += each.reasons;
        }
        return all;
    };
    EXPECT_TRUE(reasons("SP$ ChangeZone | Defined$ ChosenCard | Origin$ Exile | Destination$ Battlefield | "
                        "StaticEffect$ Animate")
                    .isEmpty());
    // A targeted pick out of exile, and a chosen card from the library, stay manual.
    EXPECT_FALSE(reasons("SP$ ChangeZone | ValidTgts$ Creature | Origin$ Exile | Destination$ Battlefield | "
                         "StaticEffect$ Animate")
                     .isEmpty());
    EXPECT_FALSE(reasons("SP$ ChangeZone | Defined$ ChosenCard | Origin$ Library | Destination$ Battlefield | "
                         "StaticEffect$ Animate")
                     .isEmpty());
    // The exiled-with player form is read only without a target and not on Incubate.
    EXPECT_TRUE(reasons("SP$ Manifest | DefinedPlayer$ Player.HasCardsInExile_Card.ExiledWithSource_GE1").isEmpty());
    EXPECT_FALSE(
        reasons("SP$ Manifest | ValidTgts$ Player | DefinedPlayer$ Player.HasCardsInExile_Card.ExiledWithSource_GE1")
            .isEmpty());
    EXPECT_FALSE(reasons("SP$ Incubate | DefinedPlayer$ Player.HasCardsInExile_Card.ExiledWithSource_GE1").isEmpty());
    EXPECT_FALSE(reasons("SP$ Manifest | DefinedPlayer$ Player.HasCardsInExile_Card.ExiledWithSource_GE2").isEmpty());
}

TEST_F(T8_815Test, ChosenCardLeavesExileWithItsTypeAndUndoTakesItBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::EXILE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(castPicking(p, QStringLiteral("Test Exile Chosen"), bear), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    const EndOfTurnBuff &buff = game->getEotBuffs().first();
    EXPECT_EQ(buff.duration.kind, serverrules::Duration::Kind::Permanent);
    EXPECT_EQ(buff.addTypes, QStringList{QStringLiteral("Nightmare")});
    EXPECT_EQ(buff.targetCardId, bear->getId());
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE));
}

TEST_F(T8_815Test, ManifestByThePlayersHoldingWhatTheSourceExiledAndUndoTakesItBack)
{
    startGame();
    Server_Card *host = enter(players[0], QStringLiteral("Test Exile Host"));
    ASSERT_NE(host, nullptr);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(activatePicking(players[0], host, bear, 0), Response::RespOk);
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE));
    const int mine = players[0]->getZones().value(ZoneNames::TABLE)->getCards().size();
    const int theirs = players[1]->getZones().value(ZoneNames::TABLE)->getCards().size();
    const int library = players[0]->getZones().value(ZoneNames::DECK)->getCards().size();
    ASSERT_EQ(activatePicking(players[0], host, nullptr, 1), Response::RespOk);
    const auto &table = players[0]->getZones().value(ZoneNames::TABLE)->getCards();
    ASSERT_EQ(table.size(), mine + 1);
    EXPECT_TRUE(table.last()->getFaceDown());
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), library - 1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), theirs);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), mine);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), library);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE));
}
