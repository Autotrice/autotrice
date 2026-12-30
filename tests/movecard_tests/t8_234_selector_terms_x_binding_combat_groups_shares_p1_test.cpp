/** @file t8_234_selector_terms_x_binding_combat_groups_shares_p1_test.cpp
 *  @brief t8-234 part 1: shares-with references to a nested `Valid <selector>` (Dig, ChangeZone) and
 *  `ExiledWithSource` in `GainsAbilitiesOf$` statics. Made-up cards.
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
    // The static reads the cards its own ability exiled: the exile record answers `ExiledWithSource`.
    {"vault", "Name:Test Vault\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | "
              "Hidden$ True | Mandatory$ True | ChangeNum$ 1 | SpellDescription$ Exile a creature card from your "
              "graveyard.\n"
              "S:Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | "
              "GainsAbilitiesOf$ Creature.ExiledWithSource | GainsAbilitiesOfZones$ Exile\n"},
    {"beast", "Name:Test Beast\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\n"
              "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 3 | SpellDescription$ Gain 3 life.\n"},
    // A library Dig that takes a creature sharing no creature type with a creature you control.
    {"digger", "Name:Test Digger\nManaCost:1 G\nTypes:Sorcery\n"
               "A:SP$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ 1 | "
               "ChangeValid$ Creature.!sharesCreatureTypeWith Valid Creature.YouCtrl | DestinationZone$ Hand\n"},
    {"mover", "Name:Test Mover\nManaCost:1 G\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | Hidden$ True | "
              "ChangeType$ Land.Basic+!sharesLandTypeWith Valid Land.YouCtrl | ChangeNum$ 1 | "
              "ShuffleNonMandatory$ True\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"elfkin", "Name:Test Elfkin\nManaCost:G\nTypes:Creature Elf Scout\nPT:1/1\n"},
    {"goblin", "Name:Test Goblin\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    {"island", "Name:Test Island\nTypes:Basic Land Island\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"filler", "Name:Test Filler\nManaCost:1\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Vault", "Test Beast", "Test Digger", "Test Mover", "Test Elf", "Test Elfkin",
                             "Test Goblin", "Test Island", "Test Forest"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Filler", "main");
    }
    deck.addCard("Test Forest", "main"); // a second one: one on the board, one in the library
    return deck.writeToString_Native().toStdString();
}

} // namespace

class T8_234SelectorSharesP1Test : public ::testing::Test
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

// `ChangeValid$ Creature.!sharesCreatureTypeWith Valid Creature.YouCtrl` (Radagast the Brown): the nested selector
// is the creatures you control, so a looked card sharing a creature type with one of them is not taken.
TEST_F(T8_234SelectorSharesP1Test, DigReadsTheCreatureTypesOfTheCreaturesYouControl)
{
    startGame();
    Server_Card *digger = put(players[0], QStringLiteral("Test Digger"), ZoneNames::STACK);
    put(players[0], QStringLiteral("Test Goblin"), ZoneNames::TABLE);
    emptyLibraryExcept(players[0], {QStringLiteral("Test Elf")});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], digger, ges), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, QStringLiteral("Test Elf")));
    // Undo takes the whole action back: the Elf returns to the library.
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_FALSE(inZone(players[0], ZoneNames::HAND, QStringLiteral("Test Elf")));
    EXPECT_TRUE(inZone(players[0], ZoneNames::DECK, QStringLiteral("Test Elf")));
}

TEST_F(T8_234SelectorSharesP1Test, DigKeepsACardThatSharesACreatureTypeWithYourCreature)
{
    startGame();
    Server_Card *digger = put(players[0], QStringLiteral("Test Digger"), ZoneNames::STACK);
    put(players[0], QStringLiteral("Test Goblin"), ZoneNames::TABLE);
    put(players[0], QStringLiteral("Test Elfkin"), ZoneNames::TABLE); // an Elf, like the looked card
    emptyLibraryExcept(players[0], {QStringLiteral("Test Elf")});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], digger, ges), Response::RespOk);
    EXPECT_FALSE(inZone(players[0], ZoneNames::HAND, QStringLiteral("Test Elf")));
}

// `ChangeType$ Land.Basic+!sharesLandTypeWith Valid Land.YouCtrl` (Hiveheart Shaman): a basic land sharing no land
// type with a land you control may enter.
TEST_F(T8_234SelectorSharesP1Test, ChangeZoneReadsTheLandTypesOfTheLandsYouControl)
{
    startGame();
    Server_Card *mover = put(players[0], QStringLiteral("Test Mover"), ZoneNames::STACK);
    put(players[0], QStringLiteral("Test Island"), ZoneNames::TABLE);
    emptyLibraryExcept(players[0], {QStringLiteral("Test Forest")});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], mover, ges), Response::RespOk) << refusalOf(ges).toStdString();
    if (pendingId(game) != 0) {
        ASSERT_EQ(answer(0, ges), Response::RespOk);
    }
    bool onTable = false;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        onTable = onTable || card->getName() == QStringLiteral("Test Forest");
    }
    EXPECT_TRUE(onTable);
}

TEST_F(T8_234SelectorSharesP1Test, ChangeZoneSkipsABasicLandSharingATypeWithYourLand)
{
    startGame();
    Server_Card *mover = put(players[0], QStringLiteral("Test Mover"), ZoneNames::STACK);
    put(players[0], QStringLiteral("Test Forest"), ZoneNames::TABLE);
    emptyLibraryExcept(players[0], {QStringLiteral("Test Forest")});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], mover, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(pendingId(game), 0u); // nothing matches: nobody is asked
    int forests = 0;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        forests += card->getName() == QStringLiteral("Test Forest") ? 1 : 0;
    }
    EXPECT_EQ(forests, 1); // the one already there; the library card stayed
}

// `GainsAbilitiesOf$ Creature.ExiledWithSource` (Dark Impostor): a creature card the Vault exiled is in its exile
// record, so the Vault gains its activated ability.
TEST_F(T8_234SelectorSharesP1Test, GainsAbilitiesOfExiledWithSourceCards)
{
    startGame();
    Server_Card *vault = put(players[0], QStringLiteral("Test Vault"), ZoneNames::TABLE);
    Server_Card *beast = put(players[0], QStringLiteral("Test Beast"), ZoneNames::GRAVE);
    ASSERT_NE(vault, nullptr);
    ASSERT_NE(beast, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], vault, 0, ges), Response::RespOk);
    Server_Card *token = stackTop();
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(beast->getZone()->getName(), QLatin1String(ZoneNames::EXILE));

    bool granted = false;
    for (const GainedAbility &ability : gainedAbilitiesOf(game, server.library, vault)) {
        granted = granted || ability.printedOn == beast;
    }
    EXPECT_TRUE(granted);

    // Undo takes the exile and the record back as one unit.
    const int beastId = beast->getId();
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(beastId), nullptr);
    bool stillGranted = false;
    for (const GainedAbility &ability : gainedAbilitiesOf(game, server.library, vault)) {
        stillGranted = stillGranted || ability.printedOn == beast;
    }
    EXPECT_FALSE(stillGranted);
}

int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
