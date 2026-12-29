/** @file fix_3135_chosen_player_left_and_graveyard_test.cpp
 *  @brief #3135: a creature whose power and toughness count what its chosen player has (Nyxathid, Lost Order of Jarkeld
 *         and five more). Real card scripts without their descriptions; three players, so a wrong player shows.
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"nyxathid", "Name:Nyxathid\n"
                 "ManaCost:1 B B\n"
                 "Types:Creature Elemental\n"
                 "PT:7/7\n"
                 "K:ETBReplacement:Other:ChooseP\n"
                 "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent\n"
                 "S:Mode$ Continuous | AffectedDefined$ Self | AddPower$ -X | AddToughness$ -X\n"
                 "SVar:X:Count$ValidHand Card.ChosenCtrl\n"},
    {"lost_order_of_jarkeld",
     "Name:Lost Order of Jarkeld\n"
     "ManaCost:2 W W\n"
     "Types:Creature Human Knight\n"
     "PT:1/1\n"
     "K:ETBReplacement:Other:ChooseP\n"
     "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent\n"
     "S:Mode$ Continuous | EffectZone$ Battlefield | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
     "SVar:X:Count$Valid Creature.ChosenCtrl/Plus.1\n"},
    {"pallimud", "Name:Pallimud\n"
                 "ManaCost:2 R\n"
                 "Types:Creature Beast\n"
                 "PT:*/3\n"
                 "K:ETBReplacement:Other:ChooseP\n"
                 "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent\n"
                 "S:Mode$ Continuous | EffectZone$ Battlefield | CharacteristicDefining$ True | SetPower$ X\n"
                 "SVar:X:Count$Valid Land.tapped+ChosenCtrl\n"},
    {"skyshroud_war_beast",
     "Name:Skyshroud War Beast\n"
     "ManaCost:1 G\n"
     "Types:Creature Beast\n"
     "PT:*/*\n"
     "K:Trample\n"
     "K:ETBReplacement:Other:ChooseP\n"
     "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent\n"
     "S:Mode$ Continuous | EffectZone$ Battlefield | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
     "SVar:X:Count$Valid Land.nonBasic+ChosenCtrl\n"},
    {"haunting_apparition", "Name:Haunting Apparition\n"
                            "ManaCost:1 U B\n"
                            "Types:Creature Spirit\n"
                            "PT:1+*/2\n"
                            "K:Flying\n"
                            "K:ETBReplacement:Other:ChooseP\n"
                            "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent\n"
                            "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X\n"
                            "SVar:X:Count$ValidGraveyard Creature.Green+ChosenCtrl/Plus.1\n"},
    {"entropic_specter", "Name:Entropic Specter\n"
                         "ManaCost:3 B B\n"
                         "Types:Creature Specter Spirit\n"
                         "PT:*/*\n"
                         "K:Flying\n"
                         "K:ETBReplacement:Other:ChooseP\n"
                         "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent\n"
                         "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
                         "SVar:X:Count$ValidHand Card.ChosenCtrl\n"
                         "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ TrigDiscard | "
                         "TriggerZones$ Battlefield\n"
                         "SVar:TrigDiscard:DB$ Discard | Defined$ TriggeredTarget | NumCards$ 1 | Mode$ TgtChoose\n"},
    {"sewer_nemesis", "Name:Sewer Nemesis\n"
                      "ManaCost:3 B\n"
                      "Types:Creature Horror\n"
                      "PT:*/*\n"
                      "K:ETBReplacement:Other:ChooseP\n"
                      "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player\n"
                      "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
                      "SVar:X:Count$ValidGraveyard Card.ChosenCtrl\n"
                      "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player.Chosen | Execute$ TrigMill "
                      "| TriggerZones$ Battlefield\n"
                      "SVar:TrigMill:DB$ Mill | Defined$ TriggeredActivator | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\n"
             "ManaCost:1 G\n"
             "Types:Creature Bear\n"
             "PT:2/2\n"},
    {"cave", "Name:Test Cave\n"
             "ManaCost:no cost\n"
             "Types:Land\n"},
    {"forest", "Name:Forest\n"
               "Types:Basic Land Forest\n"},
    {"steal", "Name:Test Steal\n"
              "ManaCost:3 U\n"
              "Types:Sorcery\n"
              "A:SP$ GainControl | ValidTgts$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Nyxathid", "Lost Order of Jarkeld", "Pallimud", "Skyshroud War Beast",
                             "Haunting Apparition", "Entropic Specter", "Sewer Nemesis", "Test Steal"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Cave", "main");
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChosenPlayerRealCardsTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        Server_CardZone *from = card->getZone();
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(
            from->getName() == ZoneNames::DECK ? int(from->getCards().indexOf(card)) : card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        ADD_FAILURE() << "the card did not move";
        return nullptr;
    }

    /// Moves the first card called @p name from @p player's library.
    static Server_Card *put(Server_Player *player, const QString &name, const char *toZone)
    {
        for (Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            if (card->getName() == name) {
                return move(player, card, toZone);
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in the library";
        return nullptr;
    }

    static void putSeveral(Server_Player *player, int count, const QString &name, const char *toZone)
    {
        for (int i = 0; i < count; ++i) {
            ASSERT_NE(put(player, name, toZone), nullptr);
        }
    }

    static void draw(Server_Player *player, int count)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(count);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    static void tap(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value("1");
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *spell)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        return send(player, command);
    }

    static void undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    static void concede(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_Concede::ext);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    static Server_Card *named(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// Player 0's @p name enters, from the stack or by hand, and @p chosen is picked.
    Server_Card *enter(const QString &name, Server_Player *chosen, bool fromStack = true)
    {
        Server_Card *card = put(players[0], name, fromStack ? ZoneNames::STACK : ZoneNames::TABLE);
        if (!card) {
            return nullptr;
        }
        if (fromStack) {
            EXPECT_EQ(resolve(players[0], card), Response::RespOk);
        }
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question for " << name.toStdString();
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].playerId == chosen->getPlayerId()) {
                cmd->add_option(i);
            }
        }
        EXPECT_EQ(cmd->option_size(), 1);
        EXPECT_EQ(send(players[0], command), Response::RespOk);
        return named(players[0], ZoneNames::TABLE, name);
    }

    static std::string pt(const Server_Card *card)
    {
        return card ? card->getPT().toStdString() : std::string("not there");
    }
};

TEST_F(ChosenPlayerRealCardsTest, NyxathidFollowsTheChosenPlayersHand)
{
    draw(players[1], 4);
    draw(players[2], 2);
    for (const bool fromStack : {true, false}) {
        SCOPED_TRACE(fromStack ? "from the stack" : "by hand");
        Server_Card *nyxathid = enter("Nyxathid", players[1], fromStack);
        EXPECT_EQ(pt(nyxathid), "3/3");
        draw(players[2], 1); // not the chosen player
        EXPECT_EQ(pt(nyxathid), "3/3");
        draw(players[1], 1);
        EXPECT_EQ(pt(nyxathid), "2/2");
        move(players[1], zone(players[1], ZoneNames::HAND)->getCards().first(), ZoneNames::GRAVE);
        EXPECT_EQ(pt(nyxathid), "3/3");
        ASSERT_NE(move(players[0], nyxathid, ZoneNames::DECK), nullptr);
    }
}

TEST_F(ChosenPlayerRealCardsTest, LostOrderFollowsTheChosenPlayersCreatures)
{
    putSeveral(players[1], 4, "Test Bear", ZoneNames::TABLE);
    putSeveral(players[2], 1, "Test Bear", ZoneNames::TABLE);
    for (const bool fromStack : {true, false}) {
        SCOPED_TRACE(fromStack ? "from the stack" : "by hand");
        Server_Card *order = enter("Lost Order of Jarkeld", players[1], fromStack);
        EXPECT_EQ(pt(order), "5/5");
        put(players[2], "Test Bear", ZoneNames::TABLE); // not the chosen player
        EXPECT_EQ(pt(order), "5/5");
        put(players[1], "Test Bear", ZoneNames::TABLE);
        EXPECT_EQ(pt(order), "6/6");
        move(players[1], named(players[1], ZoneNames::TABLE, "Test Bear"), ZoneNames::GRAVE);
        EXPECT_EQ(pt(order), "5/5");
        ASSERT_NE(move(players[0], order, ZoneNames::DECK), nullptr);
    }
}

TEST_F(ChosenPlayerRealCardsTest, TheOtherOpponentCanBeChosen)
{
    draw(players[1], 4);
    draw(players[2], 2);
    putSeveral(players[1], 4, "Test Bear", ZoneNames::TABLE);
    putSeveral(players[2], 1, "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(pt(enter("Nyxathid", players[2])), "5/5");
    EXPECT_EQ(pt(enter("Lost Order of Jarkeld", players[2])), "2/2");
}

/// The other cards #3135 names: tapped lands, nonbasic lands, green creature cards in a graveyard, a hand, a graveyard.
TEST_F(ChosenPlayerRealCardsTest, TheOtherCardsWithSuchALine)
{
    for (int p : {1, 2}) {
        const int n = p == 1 ? 3 : 1;
        draw(players[p], n + 1);
        for (int i = 0; i < n; ++i) {
            tap(players[p], put(players[p], "Test Cave", ZoneNames::TABLE));
        }
        ASSERT_NE(put(players[p], "Forest", ZoneNames::TABLE), nullptr);
        putSeveral(players[p], n, "Test Bear", ZoneNames::GRAVE);
        ASSERT_NE(put(players[p], "Forest", ZoneNames::GRAVE), nullptr);
    }
    EXPECT_EQ(pt(enter("Pallimud", players[1])), "3/3");
    EXPECT_EQ(pt(enter("Skyshroud War Beast", players[1])), "3/3");
    EXPECT_EQ(pt(enter("Haunting Apparition", players[1])), "4/2");
    EXPECT_EQ(pt(enter("Entropic Specter", players[1])), "4/4");
    EXPECT_EQ(pt(enter("Sewer Nemesis", players[1])), "4/4");
    put(players[2], "Test Bear", ZoneNames::GRAVE); // not the chosen player
    EXPECT_EQ(pt(named(players[0], ZoneNames::TABLE, "Haunting Apparition")), "4/2");
    EXPECT_EQ(pt(named(players[0], ZoneNames::TABLE, "Sewer Nemesis")), "4/4");
}

/// Three graveyards that differ in size and in green creatures, so counting the wrong one shows. Sewer Nemesis may also
/// choose its own controller.
TEST_F(ChosenPlayerRealCardsTest, OnlyTheChosenPlayersGraveyardCounts)
{
    const int bears[3] = {1, 3, 0};
    const int forests[3] = {4, 0, 1};
    for (int p = 0; p < 3; ++p) {
        putSeveral(players[p], bears[p], "Test Bear", ZoneNames::GRAVE);
        putSeveral(players[p], forests[p], "Forest", ZoneNames::GRAVE);
    }
    const auto size = [](int n) { return std::to_string(n) + "/" + std::to_string(n); };
    for (int p = 0; p < 3; ++p) {
        SCOPED_TRACE(p);
        const int all = bears[p] + forests[p];
        Server_Card *nemesis = enter("Sewer Nemesis", players[p]);
        EXPECT_EQ(pt(nemesis), size(all));
        Server_Card *apparition = p == 0 ? nullptr : enter("Haunting Apparition", players[p]);
        if (apparition) {
            EXPECT_EQ(pt(apparition), std::to_string(bears[p] + 1) + "/2");
        }
        ASSERT_NE(put(players[p], "Test Bear", ZoneNames::GRAVE), nullptr);
        EXPECT_EQ(pt(nemesis), size(all + 1));
        if (apparition) {
            EXPECT_EQ(pt(apparition), std::to_string(bears[p] + 2) + "/2");
            ASSERT_NE(move(players[0], apparition, ZoneNames::DECK), nullptr);
        }
        ASSERT_NE(nemesis, nullptr);
        ASSERT_NE(move(players[0], nemesis, ZoneNames::DECK), nullptr);
    }
}

/// Another player taking the creature doesn't change who was chosen, even when that is the chosen player.
TEST_F(ChosenPlayerRealCardsTest, AControlChangeKeepsTheChosenPlayer)
{
    draw(players[1], 4);
    draw(players[2], 2);
    ASSERT_NE(enter("Nyxathid", players[1]), nullptr);
    for (int thief : {2, 1}) {
        SCOPED_TRACE(thief);
        Server_Card *nyxathid = nullptr;
        for (Server_Player *player : players) {
            nyxathid = nyxathid ? nyxathid : named(player, ZoneNames::TABLE, "Nyxathid");
        }
        ASSERT_NE(nyxathid, nullptr);
        Server_Card *spell = put(players[thief], "Test Steal", ZoneNames::STACK);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(thief);
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(nyxathid->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(nyxathid->getId());
        ASSERT_EQ(send(players[thief], command), Response::RespOk);
        ASSERT_EQ(resolve(players[thief], spell), Response::RespOk);
        EXPECT_EQ(pt(named(players[thief], ZoneNames::TABLE, "Nyxathid")), "3/3");
    }
}

TEST_F(ChosenPlayerRealCardsTest, UndoTakesTheChoiceBackAndItCanBeMadeAgain)
{
    putSeveral(players[1], 4, "Test Bear", ZoneNames::TABLE);
    putSeveral(players[2], 1, "Test Bear", ZoneNames::TABLE);
    // By hand the card stays and only the choice is taken back: nothing chosen, so the printed size.
    Server_Card *order = enter("Lost Order of Jarkeld", players[1], false);
    ASSERT_EQ(pt(order), "5/5");
    undo(players[0]);
    EXPECT_EQ(pt(named(players[0], ZoneNames::TABLE, "Lost Order of Jarkeld")), "1/1");
    // From the stack the spell goes back too, and another player can be chosen.
    draw(players[1], 4);
    draw(players[2], 2);
    ASSERT_EQ(pt(enter("Nyxathid", players[1])), "3/3");
    undo(players[0]);
    Server_Card *spell = named(players[0], ZoneNames::STACK, "Nyxathid");
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(move(players[0], spell, ZoneNames::DECK), nullptr);
    EXPECT_EQ(pt(enter("Nyxathid", players[2])), "5/5");
}

/// A chosen player who left the game has nothing to count (the rulings on these cards), and the other opponent isn't
/// counted instead.
TEST_F(ChosenPlayerRealCardsTest, AChosenPlayerWhoLeftCountsAsNothing)
{
    draw(players[1], 4);
    draw(players[2], 2);
    for (int p : {1, 2}) {
        putSeveral(players[p], 3, "Test Bear", ZoneNames::TABLE);
        putSeveral(players[p], 2, "Test Bear", ZoneNames::GRAVE);
    }
    ASSERT_EQ(pt(enter("Nyxathid", players[1])), "3/3");
    ASSERT_EQ(pt(enter("Lost Order of Jarkeld", players[1])), "4/4");
    ASSERT_EQ(pt(enter("Haunting Apparition", players[1])), "3/2");
    ASSERT_EQ(pt(enter("Entropic Specter", players[1])), "4/4");
    ASSERT_EQ(pt(enter("Sewer Nemesis", players[1])), "2/2");
    concede(players[1]);
    EXPECT_EQ(pt(named(players[0], ZoneNames::TABLE, "Nyxathid")), "7/7");
    EXPECT_EQ(pt(named(players[0], ZoneNames::TABLE, "Lost Order of Jarkeld")), "1/1");
    EXPECT_EQ(pt(named(players[0], ZoneNames::TABLE, "Haunting Apparition")), "1/2");
    // These two stay on the battlefield: the server leaves a 0/0 with an "as it enters" choice to the player.
    EXPECT_EQ(pt(named(players[0], ZoneNames::TABLE, "Entropic Specter")), "0/0");
    EXPECT_EQ(pt(named(players[0], ZoneNames::TABLE, "Sewer Nemesis")), "0/0");
}

} // namespace
