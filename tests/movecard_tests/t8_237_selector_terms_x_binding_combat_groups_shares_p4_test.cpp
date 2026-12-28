/** @file t8_237_selector_terms_x_binding_combat_groups_shares_p4_test.cpp
 *  @brief t8-237 part 4: `CantBeCast` with `sharesNameWith ExiledWith` / `Remembered.ExiledWithSource` /
 *  `ValidExile Card.ExiledWithSource` reads the cards the hosting permanent exiled. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::CAST_RESTRICTED) {
                ++castNotices;
            }
        }
    }
    int castNotices = 0;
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
    // Exiles a creature card from your graveyard; opponents can't cast spells named like an exiled card.
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | "
               "Hidden$ True | Mandatory$ True | ChangeNum$ 1 | SpellDescription$ Exile a creature card.\n"
               "S:Mode$ CantBeCast | ValidCard$ Card.nonLand+sharesNameWith ValidExile Card.ExiledWithSource | "
               "Caster$ Opponent | Description$ x\n"},
    {"binder", "Name:Test Binder\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | "
               "Hidden$ True | Mandatory$ True | ChangeNum$ 1 | SpellDescription$ Exile a creature card.\n"
               "S:Mode$ CantBeCast | ValidCard$ Card.sharesNameWith ExiledWith | Caster$ Opponent | Description$ x\n"},
    {"keeper", "Name:Test Keeper\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | "
               "Hidden$ True | Mandatory$ True | ChangeNum$ 1 | SpellDescription$ Exile a creature card.\n"
               "S:Mode$ CantBeCast | ValidCard$ Card.nonLand+sharesNameWith Remembered.ExiledWithSource | "
               "Caster$ Opponent | Description$ x\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"goblin", "Name:Test Goblin\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    {"filler", "Name:Test Filler\nManaCost:1\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Warden", "Test Binder", "Test Keeper", "Test Elf", "Test Elf", "Test Goblin"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Filler", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class T8_237SelectorSharesP4Test : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    /// Whether @p name is in @p player's @p zone.
    static bool inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return true;
            }
        }
        return false;
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves every library card whose name is not in @p keep to the graveyard, so the next look sees only those.
    static void emptyLibraryExcept(Server_Player *player, const QStringList &keep)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *grave = zone(player, ZoneNames::GRAVE);
        const QList<Server_Card *> cards = deck->getCards();
        int index = 0;
        for (Server_Card *card : cards) {
            if (keep.contains(card->getName())) {
                ++index;
                continue;
            }
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, grave, 0, 0), Response::RespOk);
        }
    }

    static unsigned pendingId(const Server_Game *game)
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// The reason of a refused resolve, as the game log notice carries it.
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

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId(game));
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undo(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    Response::ResponseCode castFromHand(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Exiles a Test Elf from the graveyard with @p host's ability, then has the other player cast @p castName.
    /// Returns the cast notices the caster saw.
    int exileThenCast(const char *hostName, const QString &castName)
    {
        startGame();
        Server_Card *host = put(players[0], QString::fromLatin1(hostName), ZoneNames::TABLE);
        Server_Card *elf = put(players[0], QStringLiteral("Test Elf"), ZoneNames::GRAVE);
        Server_Card *theirCard = put(players[1], castName, ZoneNames::HAND);
        EXPECT_TRUE(host && elf && theirCard);
        if (!host || !elf || !theirCard) {
            return -1;
        }
        GameEventStorage ges;
        EXPECT_EQ(activate(players[0], host, 0, ges), Response::RespOk);
        Server_Card *token = stackTop();
        EXPECT_NE(token, nullptr);
        EXPECT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_EQ(elf->getZone()->getName(), QLatin1String(ZoneNames::EXILE));
        const int before = uis[1]->castNotices;
        EXPECT_EQ(castFromHand(players[1], theirCard), Response::RespOk);
        return uis[1]->castNotices - before;
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(index);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }
};

// `sharesNameWith ValidExile Card.ExiledWithSource` (Ashiok's Erasure family): a spell named like the exiled card
// is refused for the opponent; a differently named spell is not.
TEST_F(T8_237SelectorSharesP4Test, ValidExileReferenceRefusesASpellWithTheExiledName)
{
    EXPECT_EQ(exileThenCast("Test Warden", QStringLiteral("Test Elf")), 1);
}

TEST_F(T8_237SelectorSharesP4Test, ValidExileReferenceAllowsAnotherName)
{
    EXPECT_EQ(exileThenCast("Test Warden", QStringLiteral("Test Goblin")), 0);
}

// `sharesNameWith ExiledWith` (Ixalan's Binding family).
TEST_F(T8_237SelectorSharesP4Test, ExiledWithReferenceRefusesASpellWithTheExiledName)
{
    EXPECT_EQ(exileThenCast("Test Binder", QStringLiteral("Test Elf")), 1);
}

TEST_F(T8_237SelectorSharesP4Test, ExiledWithReferenceAllowsAnotherName)
{
    EXPECT_EQ(exileThenCast("Test Binder", QStringLiteral("Test Goblin")), 0);
}

// `sharesNameWith Remembered.ExiledWithSource` (Circle of Confinement family).
TEST_F(T8_237SelectorSharesP4Test, RememberedExiledWithSourceReferenceRefusesASpellWithTheExiledName)
{
    EXPECT_EQ(exileThenCast("Test Keeper", QStringLiteral("Test Elf")), 1);
}

// Before anything is exiled the set is empty: nothing shares a name with it.
TEST_F(T8_237SelectorSharesP4Test, NothingExiledRefusesNothing)
{
    startGame();
    put(players[0], QStringLiteral("Test Binder"), ZoneNames::TABLE);
    Server_Card *theirCard = put(players[1], QStringLiteral("Test Elf"), ZoneNames::HAND);
    ASSERT_NE(theirCard, nullptr);
    EXPECT_EQ(castFromHand(players[1], theirCard), Response::RespOk);
    EXPECT_EQ(uis[1]->castNotices, 0);
}

int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
