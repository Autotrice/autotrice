/** @file attached_choose_color_test.cpp
 *  @brief t8-411: `Event$ Attached` ChooseColor (Sanctuary Blade shape) is made as the attach happens, whatever
 *         attaches the Equipment, and not when the attach does nothing (CR 701.3b). Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"sword",
     "Name:Test Sword\nManaCost:1\nTypes:Artifact Equipment\n"
     "R:Event$ Attached | ValidCard$ Card.Self | ValidTarget$ Creature | ReplaceWith$ ChooseColor | ActiveZones$ "
     "Battlefield | Description$ As CARDNAME becomes attached to a creature, choose a color.\n"
     "SVar:ChooseColor:DB$ ChooseColor | Defined$ You\nK:Equip:0\n"},
    // The host is named by Defined$ (Self); the one target is the attacher (Object$ Targeted), no TargetMin/TargetMax.
    {"armorer",
     "Name:Test Armorer\nManaCost:3\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAttach | "
     "TriggerDescription$ When CARDNAME enters, attach target Equipment you control to it.\n"
     "SVar:TrigAttach:DB$ Attach | ValidTgts$ Equipment.YouCtrl | Object$ Targeted | Defined$ Self\n"},
    // Attaches every Equipment you control to itself (no targets), so two Equipment ask two colour questions.
    {"gatherer",
     "Name:Test Gatherer\nManaCost:3\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAttach | "
     "TriggerDescription$ When CARDNAME enters, attach all Equipment you control to it.\n"
     "SVar:TrigAttach:DB$ Attach | Object$ Valid Equipment.YouCtrl | Defined$ Self\n"},
    // An opponent's effect attaches the Equipment: any Equipment, not just the caster's.
    {"thief",
     "Name:Test Thief\nManaCost:3\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAttach | "
     "TriggerDescription$ When CARDNAME enters, attach target Equipment to it.\n"
     "SVar:TrigAttach:DB$ Attach | ValidTgts$ Equipment | Object$ Targeted | Defined$ Self\n"},
    // Token-tail: the Equipment makes a token and attaches itself to it, which doesn't go through the attach handler.
    {"forge",
     "Name:Test Forge Sword\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:3\n"
     "R:Event$ Attached | ValidCard$ Card.Self | ValidTarget$ Creature | ReplaceWith$ ChooseColor | ActiveZones$ "
     "Battlefield | Description$ As CARDNAME becomes attached to a creature, choose a color.\n"
     "SVar:ChooseColor:DB$ ChooseColor | Defined$ You\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigToken | "
     "TriggerDescription$ When CARDNAME enters, create a token, then attach CARDNAME to it.\n"
     "SVar:TrigToken:DB$ Token | TokenScript$ tok_soldier | RememberTokens$ True | SubAbility$ DBAttach\n"
     "SVar:DBAttach:DB$ Attach | Defined$ Remembered | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // t8-965: a name then a creature type chosen as it becomes attached (Psychic Paper shape).
    {"paper",
     "Name:Test Psychic Paper\nManaCost:1\nTypes:Artifact Equipment\n"
     "R:Event$ Attached | ValidCard$ Card.Self | ValidTarget$ Creature | ReplaceWith$ ChooseName | ActiveZones$ "
     "Battlefield | Description$ As CARDNAME becomes attached to a creature, choose a creature card name and a "
     "creature type.\n"
     "SVar:ChooseName:DB$ NameCard | Defined$ You | ValidCards$ Creature | ValidDescription$ creature card | "
     "SubAbility$ ChooseCT\n"
     "SVar:ChooseCT:DB$ ChooseType | Defined$ You | Type$ Creature\nK:Equip:2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Sword", "main");
        deck.addCard("Test Armorer", "main");
        deck.addCard("Test Thief", "main");
        deck.addCard("Test Gatherer", "main");
        deck.addCard("Test Forge Sword", "main");
        deck.addCard("Test Psychic Paper", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AttachedChooseColorTest : public ::testing::Test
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
        server.library.addTokenScript("tok_soldier",
                                      "Name:Soldier\nManaCost:no cost\nTypes:Creature Soldier\nPT:1/1\n");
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

    /// Moves a card from hand to the battlefield by a client command, so its enters trigger fires.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = nullptr;
        for (Server_Card *c : zone(player, ZoneNames::HAND)->getCards()) {
            if (c->getName() == name) {
                card = c;
                break;
            }
        }
        if (!card) {
            card = put(player, name, ZoneNames::HAND);
        }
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
        return zone(player, ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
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
};

unsigned pendingId(const Server_Game *game)
{
    return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
}

// Another card's Attach moves the Equipment: the choice is asked and stored just the same.
TEST_F(AttachedChooseColorTest, AnotherCardsAttachAsksForTheColor)
{
    startGame();
    Server_Card *sword = put(players[0], "Test Sword");
    Server_Card *armorer = enter(players[0], "Test Armorer");
    ASSERT_NE(armorer, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, sword), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    ASSERT_NE(pendingId(game), 0u);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(pendingId(game));
    cmd.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage answerGes;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, answerGes), Response::RespOk);
    EXPECT_EQ(sword->getParentCard(), armorer);
    EXPECT_EQ(sword->getChosenColor(), QString("White"));
}

// Equipping the creature it is already on does nothing: no question, and the colour stays.
TEST_F(AttachedChooseColorTest, EquippingTheSameCreatureAgainKeepsTheColor)
{
    startGame();
    Server_Card *sword = put(players[0], "Test Sword");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(sword, nullptr);
    ASSERT_NE(bear, nullptr);
    auto equipBear = [&](GameEventStorage &ges) {
        Command_ActivateAbility cmd;
        cmd.set_card_id(sword->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        const Response::ResponseCode code = players[0]->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
        const Response::ResponseCode aimed = arrow(players[0], ability, bear);
        return aimed != Response::RespOk ? aimed : resolve(players[0], ability, ges);
    };
    GameEventStorage ges;
    ASSERT_EQ(equipBear(ges), Response::RespOk);
    ASSERT_NE(pendingId(game), 0u);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(pendingId(game));
    cmd.add_option(2); // Black
    ResponseContainer rc(0);
    GameEventStorage answerGes;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, answerGes), Response::RespOk);
    ASSERT_EQ(sword->getParentCard(), bear);
    ASSERT_EQ(sword->getChosenColor(), QString("Black"));

    GameEventStorage again;
    (void)equipBear(again);
    EXPECT_EQ(pendingId(game), 0u);
    EXPECT_EQ(sword->getParentCard(), bear);
    EXPECT_EQ(sword->getChosenColor(), QString("Black"));
}

// CR 109.5: another player's attach of your Equipment asks you, the Equipment's controller, for the colour.
TEST_F(AttachedChooseColorTest, AnOpponentsAttachAsksTheEquipmentsController)
{
    startGame();
    Server_Card *sword = put(players[0], "Test Sword");
    Server_Card *thief = enter(players[1], "Test Thief");
    ASSERT_NE(thief, nullptr);
    Server_Card *offer = offerOn(players[1]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[1], offer, sword), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], offer, ges), Response::RespOk);
    ASSERT_NE(pendingId(game), 0u);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
}

// One Attach of two Equipment asks one colour at a time: each answer goes to its own Equipment.
TEST_F(AttachedChooseColorTest, AttachingTwoEquipmentAsksEachInTurn)
{
    startGame();
    Server_Card *first = put(players[0], "Test Sword");
    Server_Card *second = put(players[0], "Test Sword");
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    Server_Card *gatherer = enter(players[0], "Test Gatherer");
    ASSERT_NE(gatherer, nullptr);
    if (Server_Card *offer = offerOn(players[0])) {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    }
    auto answer = [&](int option) {
        ASSERT_NE(pendingId(game), 0u);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId(game));
        cmd.add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    };
    answer(0); // White
    answer(2); // Black
    EXPECT_EQ(pendingId(game), 0u);
    EXPECT_EQ(first->getParentCard(), gatherer);
    EXPECT_EQ(second->getParentCard(), gatherer);
    QStringList colors{first->getChosenColor(), second->getChosenColor()};
    colors.sort();
    EXPECT_EQ(colors, (QStringList{"Black", "White"}));
}

// The token-tail attach doesn't go through the attach handler, so it refuses rather than attach with no colour.
TEST_F(AttachedChooseColorTest, ATokenTailAttachOfTheEquipmentIsLeftToThePlayer)
{
    startGame();
    Server_Card *forge = enter(players[0], "Test Forge Sword");
    ASSERT_NE(forge, nullptr);
    if (Server_Card *offer = offerOn(players[0])) {
        GameEventStorage ges;
        (void)resolve(players[0], offer, ges);
    }
    EXPECT_EQ(forge->getParentCard(), nullptr);
    EXPECT_EQ(forge->getChosenColor(), QString());
}

// t8-965: Psychic Paper shape. Equip asks a creature card name, then a creature type; both are stored.
class AttachedNameTypeTest : public AttachedChooseColorTest
{
protected:
    Server_Card *paper = nullptr;
    Server_Card *bear = nullptr;

    void SetUpBoard()
    {
        startGame();
        paper = put(players[0], "Test Psychic Paper");
        bear = put(players[0], "Test Bear");
        ASSERT_NE(paper, nullptr);
        ASSERT_NE(bear, nullptr);
    }

    Response::ResponseCode equipBear(GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(paper->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        const Response::ResponseCode code = players[0]->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
        const Response::ResponseCode aimed = arrow(players[0], ability, bear);
        return aimed != Response::RespOk ? aimed : resolve(players[0], ability, ges);
    }

    Response::ResponseCode answerText(const std::string &text)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId(game));
        cmd.set_text(text);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    Response::ResponseCode answerType(const QString &type)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId(game));
        const auto &options = game->getPendingResolve()->spec.options;
        for (int i = 0; i < options.size(); ++i) {
            if (options[i].key == type) {
                cmd.add_option(i);
            }
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    void cancelPrompt()
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId(game));
        cmd.set_cancel(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }
};

TEST_F(AttachedNameTypeTest, EquipAsksACreatureCardNameThenACreatureType)
{
    SetUpBoard();
    GameEventStorage ges;
    ASSERT_EQ(equipBear(ges), Response::RespOk);
    ASSERT_NE(pendingId(game), 0u);
    EXPECT_NE(answerText("Test Sword"), Response::RespOk); // not a creature card
    ASSERT_NE(pendingId(game), 0u);
    ASSERT_EQ(answerText("Test Bear"), Response::RespOk);
    ASSERT_NE(pendingId(game), 0u); // now the type
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    ASSERT_EQ(answerType("Bear"), Response::RespOk);
    EXPECT_EQ(pendingId(game), 0u);
    EXPECT_EQ(paper->getParentCard(), bear);
    EXPECT_EQ(paper->getChosenName(), QString("Test Bear"));
    EXPECT_EQ(paper->getChosenType(), QString("Bear"));
}

TEST_F(AttachedNameTypeTest, UndoRestoresBothChoicesAndTheAttach)
{
    SetUpBoard();
    GameEventStorage ges;
    ASSERT_EQ(equipBear(ges), Response::RespOk);
    ASSERT_EQ(answerText("Test Bear"), Response::RespOk);
    ASSERT_EQ(answerType("Bear"), Response::RespOk);
    ASSERT_EQ(paper->getParentCard(), bear);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(paper->getParentCard(), nullptr);
    EXPECT_TRUE(paper->getChosenName().isEmpty());
    EXPECT_TRUE(paper->getChosenType().isEmpty());
}

TEST_F(AttachedNameTypeTest, CancellingTheSecondPromptAttachesNothing)
{
    SetUpBoard();
    GameEventStorage ges;
    ASSERT_EQ(equipBear(ges), Response::RespOk);
    ASSERT_EQ(answerText("Test Bear"), Response::RespOk);
    ASSERT_NE(pendingId(game), 0u);
    cancelPrompt();
    EXPECT_EQ(pendingId(game), 0u);
    EXPECT_EQ(paper->getParentCard(), nullptr);
    EXPECT_TRUE(paper->getChosenName().isEmpty());
    EXPECT_TRUE(paper->getChosenType().isEmpty());
}

TEST_F(AttachedNameTypeTest, EquippingTheSameCreatureAgainAsksNothing)
{
    SetUpBoard();
    GameEventStorage ges;
    ASSERT_EQ(equipBear(ges), Response::RespOk);
    ASSERT_EQ(answerText("Test Bear"), Response::RespOk);
    ASSERT_EQ(answerType("Bear"), Response::RespOk);
    GameEventStorage again;
    (void)equipBear(again);
    EXPECT_EQ(pendingId(game), 0u);
    EXPECT_EQ(paper->getChosenName(), QString("Test Bear"));
}

// The two-link chain is read in order and the card is supported.
TEST(AttachedNameTypeSpec, TheChainIsReadInOrder)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[6][1]));
    const rules::CardFace &face = script.faces.first();
    EXPECT_EQ(rules::ReplacementSpec::attachedChooseSvars(face), (QStringList{"ChooseName", "ChooseCT"}));
    EXPECT_FALSE(rules::checkSupport(face).vetoed);
}

} // namespace
