/** @file t8_813_changezone_who_picks_keys_test.cpp
 *  @brief T8-813: ChangeZone keys that name who decides (`Chooser$`, `DefinedPlayer$`). A caster who looks at a
 *         target player's hand and exiles a card from it (Thought Prison, Elite Spellbinder): the server resolve
 *         with undo. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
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
    // "Look at target player's hand. Exile a card from it": the caster picks, the pick is kept on the source.
    {"watcher", "Name:Test Watcher\nManaCost:1 U\nTypes:Artifact\n"
                "A:AB$ ChangeZone | Cost$ 0 | ValidTgts$ Player | Origin$ Hand | Destination$ Exile | "
                "ChangeType$ Card | ChangeNum$ 1 | Chooser$ You | Imprint$ True | Hidden$ True\n"},
};

/// The reason of the last notice, for a failure message.
std::string refusalOf(const GameEventStorage &ges)
{
    std::string reason;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
            reason = item->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason();
        }
    }
    return reason;
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Watcher", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8813ChangeZoneWhoPicksKeysServerTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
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

    void die(Server_Player *player, Server_Card *card)
    {
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode moved = player->processGameCommand(container.game_command(0), rc, ges);
        ASSERT_EQ(moved, Response::RespOk);
        ges.sendToGame(game);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static void aim(Server_Player *caster,
                    Server_Card *spell,
                    Server_Player *targetPlayer,
                    Server_Card *targetCard,
                    const char *targetZone)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(targetPlayer->getPlayerId());
        if (targetCard) {
            arrow.set_target_zone(targetZone);
            arrow.set_target_card_id(targetCard->getId());
        } else {
            arrow.set_target_card_id(-1);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static int count(Server_Player *player, const char *zoneName)
    {
        return player->getZones().value(zoneName)->getCards().size();
    }

    static int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

QStringList allReasons(const QString &text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList out = s.vetoReasons;
    for (const rules::AbilitySupport &a : s.abilities) {
        out.append(a.reasons);
    }
    return out;
}

QString trigger(const QString &chain)
{
    return QStringLiteral("Name:Test Card\nManaCost:2 W\nTypes:Artifact\n"
                          "T:Mode$ ChangesZone | ValidCard$ Card.Self | Destination$ Battlefield | Execute$ Trig\n"
                          "SVar:Trig:DB$ ChangeZone | ") +
           chain + QLatin1Char('\n');
}
} // namespace

// Elite Spellbinder / Invasion of Gobakhan: "look at target opponent's hand, you may exile a nonland card from it".
TEST(T8813ChangeZoneWhoPicksKeysRulesTest, CasterExilesFromATargetPlayersHandAndImprints)
{
    EXPECT_EQ(allReasons(trigger("ValidTgts$ Opponent | Chooser$ You | ChangeType$ Card.nonLand | Origin$ Hand | "
                                 "Destination$ Exile | Imprint$ True")),
              QStringList{});
    // Thought Prison: the same with `ChangeNum$ 1 | Hidden$ True` on any player.
    EXPECT_EQ(allReasons(trigger("Origin$ Hand | Destination$ Exile | ChangeType$ Card.nonLand | ChangeNum$ 1 | "
                                 "ValidTgts$ Player | Chooser$ You | Imprint$ True | Hidden$ True")),
              QStringList{});
}

TEST(T8813ChangeZoneWhoPicksKeysRulesTest, OtherDestinationsAndRememberedPicksStayManual)
{
    const QString kDefinedPlayer = QStringLiteral("param:ChangeZone.DefinedPlayer");
    // Vendilion Clique: the pick goes to the library bottom and is remembered; the server does not read that yet.
    EXPECT_TRUE(allReasons(trigger("ValidTgts$ Player | Origin$ Hand | Destination$ Library | LibraryPosition$ -1 | "
                                   "ChangeType$ Card.nonLand | ChangeNum$ 1 | Hidden$ True | RememberChanged$ True | "
                                   "Chooser$ You | Optional$ True"))
                    .contains(kDefinedPlayer));
    // An imprinted pick put into the target's own hand is not read.
    EXPECT_TRUE(allReasons(trigger("ValidTgts$ Player | Origin$ Hand | Destination$ Library | ChangeType$ Card | "
                                   "Chooser$ You | Imprint$ True"))
                    .contains(kDefinedPlayer));
}

// Thought Prison: the caster picks from the target player's hand, the card is exiled and imprinted; one undo.
TEST_F(T8813ChangeZoneWhoPicksKeysServerTest, CasterPicksFromTargetsHandExilesAndImprintsAndUndoes)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Watcher", ZoneNames::TABLE);
    ASSERT_NE(watcher, nullptr);
    for (int i = 0; i < 3; ++i) {
        put(players[1], "Test Bear", ZoneNames::HAND);
    }
    const int handBefore = count(players[1], ZoneNames::HAND);
    const int exileBefore = count(players[1], ZoneNames::EXILE);
    ResponseContainer rc(0);
    Command_ActivateAbility activate;
    activate.set_card_id(watcher->getId());
    activate.set_ability_index(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    aim(players[0], ability, players[1], nullptr, nullptr);
    Command_ResolveCard cmd;
    cmd.set_card_id(ability->getId());
    GameEventStorage asked;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, asked), Response::RespOk) << noticeText(asked).toStdString();
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_GE(request.prompt().options_size(), 1) << "the caster picks from the hand: " << request.prompt().text();
    EXPECT_EQ(count(players[1], ZoneNames::HAND), handBefore) << "nothing moves until answered";
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    reply.add_option(0);
    GameEventStorage wrong;
    EXPECT_NE(players[1]->cmdPromptResponse(reply, rc, wrong), Response::RespOk) << "the target can't pick here";
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, done), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), handBefore - 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), exileBefore + 1);
    EXPECT_EQ(watcher->getImprintedCards().size(), 1) << "the pick is kept on the source";

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), handBefore);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), exileBefore);
    EXPECT_TRUE(watcher->getImprintedCards().isEmpty());
}
