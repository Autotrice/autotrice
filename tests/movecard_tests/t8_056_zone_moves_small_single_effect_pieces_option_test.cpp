/** @file t8_056_zone_moves_small_single_effect_pieces_option_test.cpp
 *  @brief TRAIN-T8-056-ZONE-MOVES-SMALL-SINGLE-EFFECT-PIECES-OPTION: small single-effect options on a zone move.
 *         ShowSacrificedCards$ on a Sacrifice, and the AttachedToPlayer / Transformed / WithCounters return shapes the
 *         server already runs. Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"covenant", "Name:Test Covenant\nManaCost:1 B\nTypes:Sorcery\n"
                 "A:SP$ Sacrifice | SacValid$ Artifact | ShowSacrificedCards$ True\n"},
    // A card named by an earlier choice returns from a graveyard with counters (Drana, the Last Bloodchief).
    {"chosenraise",
     "Name:Test Chosen Raise\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChooseCard | Defined$ You | Choices$ Creature.YouOwn | ChoiceZone$ Graveyard | Mandatory$ True | "
     "SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Graveyard | Destination$ Battlefield | "
     "WithCountersType$ P1P1\n"},
    // A double-faced Curse that died transformed back: the dies trigger targets an opponent and the card returns
    // from the graveyard transformed attached to them (Radiant Grace).
    {"grace",
     "Name:Test Grace\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.EnchantedBy | "
     "Execute$ TrigCurse | TriggerDescription$ When enchanted creature dies, return CARDNAME to the battlefield "
     "transformed attached to target opponent.\n"
     "SVar:TrigCurse:DB$ TargetOnly | ValidTgts$ Opponent | IsCurse$ True | SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
     "AttachedToPlayer$ ParentTarget | Transformed$ True | GainControl$ True\n"
     "AlternateMode:DoubleFaced\n"
     "\nALTERNATE\n\n"
     "Name:Test Grave Restraints\nManaCost:no cost\nColors:white\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Relic", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Covenant", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Chosen Raise", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Grace", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// Whether the one ability of a made-up face is automated by the support check.
bool supportedLine(const QString &line)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nA:") + line + QLatin1Char('\n');
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return false;
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    return support.abilities.size() == 1 && support.abilities[0].supported;
}

class T8056ZoneMovesSmallSingleEffectPiecesOptionTest : public ::testing::Test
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

    static Server_Card *findIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static int counterTotal(const Server_Card *card)
    {
        int total = 0;
        for (int amount : card->getCounters()) {
            total += amount;
        }
        return total;
    }

    /// Casts @p spell (no target) and answers its card pick, if one is asked, with @p choice.
    Response::ResponseCode castPicking(Server_Player *caster, const QString &spell, const Server_Card *choice)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        Command_ResolveCard cmd;
        cmd.set_card_id(onStack->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = caster->cmdResolveCard(cmd, rc, ges);
        const PendingResolve *pending = game->getPendingResolve();
        if (code != Response::RespOk || !pending) {
            return code;
        }
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].cardId == choice->getId()) {
                Command_PromptResponse answer;
                answer.set_prompt_id(pending->promptId);
                answer.add_option(unsigned(i));
                ResponseContainer answerRc(0);
                GameEventStorage answered;
                return caster->cmdPromptResponse(answer, answerRc, answered);
            }
        }
        ADD_FAILURE() << "no option for " << choice->getName().toStdString();
        return Response::RespContextError;
    }

    Response::ResponseCode attachTo(Server_Card *aura, Server_Card *host)
    {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(aura->getId());
        attach.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return aura->getZone()->getPlayer()->cmdAttachCard(attach, rc, ges);
    }

    /// Resolves @p token through the command path; returns the prompt it asked (0 when none).
    unsigned resolveAsking(Server_Player *player, Server_Card *token, ServerInfo_Prompt &lastPrompt)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(token->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                lastPrompt = event.GetExtension(Event_PromptRequest::ext).prompt();
                return lastPrompt.prompt_id();
            }
        }
        return 0;
    }

    Response::ResponseCode answer(Server_Player *player, unsigned promptId, unsigned option)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(promptId);
        cmd->add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Moves @p card between zones through the command path, so triggers run.
    Response::ResponseCode moveByCommand(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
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
};

// ShowSacrificedCards$ True only says to show the sacrificed cards, which the
// move to a public zone already does; the sacrifice is automated.
TEST_F(T8056ZoneMovesSmallSingleEffectPiecesOptionTest, ShowSacrificedCardsOnSacrificeIsSupported)
{
    EXPECT_TRUE(supportedLine(QStringLiteral("DB$ Sacrifice | SacValid$ Self | ShowSacrificedCards$ True")));
    // Positive control: the same line without the display hint.
    EXPECT_TRUE(supportedLine(QStringLiteral("DB$ Sacrifice | SacValid$ Self")));
}

TEST_F(T8056ZoneMovesSmallSingleEffectPiecesOptionTest, ShowSacrificedCardsSacrificeResolves)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *relic = put(p, QStringLiteral("Test Relic"));
    ASSERT_NE(relic, nullptr);
    Server_Card *spell = put(p, QStringLiteral("Test Covenant"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(relic->getZone() ? relic->getZone()->getName() : QString(), QString(ZoneNames::GRAVE));
}

// A double-faced Curse returned transformed from a graveyard attaches to the
// player the trigger targeted, like the exile return the server already runs.
TEST_F(T8056ZoneMovesSmallSingleEffectPiecesOptionTest, TransformedGraveyardReturnAttachedToPlayerIsSupported)
{
    EXPECT_TRUE(supportedLine(QStringLiteral(
        "DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | Transformed$ True | "
        "AttachedToPlayer$ ParentTarget")));
    // Positive control: the exile form the server already ran.
    EXPECT_TRUE(supportedLine(QStringLiteral(
        "DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | Transformed$ True | "
        "AttachedToPlayer$ ParentTarget")));
    // No transformed return into a permanent host.
    EXPECT_FALSE(supportedLine(QStringLiteral(
        "DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | Transformed$ True | "
        "AttachedTo$ Self")));
}

// A card named by an earlier choice returns from the graveyard with counters,
// the shape the server already places on any move onto the battlefield.
TEST_F(T8056ZoneMovesSmallSingleEffectPiecesOptionTest, ChosenCardReturnedFromGraveyardWithCountersIsSupported)
{
    EXPECT_TRUE(supportedLine(
        QStringLiteral("DB$ ChangeZone | Defined$ ChosenCard | Origin$ Graveyard | Destination$ Battlefield | "
                       "WithCountersType$ P1P1")));
}

TEST_F(T8056ZoneMovesSmallSingleEffectPiecesOptionTest, ChosenCardReturnedFromGraveyardResolvesWithCounters)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(castPicking(p, QStringLiteral("Test Chosen Raise"), bear), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_NE(bear->getZone(), nullptr);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE)) << "the chosen bear came back";
    EXPECT_EQ(counterTotal(bear), 1) << "WithCountersType$ P1P1";
}

// A Curse search that attaches the found card to the player the source Aura
// enchants reads the same host as the targeted form.
TEST_F(T8056ZoneMovesSmallSingleEffectPiecesOptionTest, SearchAttachedToEnchantedPlayerIsSupported)
{
    EXPECT_TRUE(supportedLine(
        QStringLiteral("DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Aura.Curse | "
                       "ChangeNum$ 1 | AttachedToPlayer$ EnchantedPlayer")));
    // A player host this slice does not read stays manual.
    EXPECT_FALSE(supportedLine(
        QStringLiteral("DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Aura.Curse | "
                       "ChangeNum$ 1 | AttachedToPlayer$ You")));
}

TEST_F(T8056ZoneMovesSmallSingleEffectPiecesOptionTest, TransformedGraveyardReturnAttachedToPlayerResolves)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, QStringLiteral("Test Bear"));
    ASSERT_NE(host, nullptr);
    Server_Card *grace = put(p, QStringLiteral("Test Grace"));
    ASSERT_NE(grace, nullptr);
    ASSERT_EQ(attachTo(grace, host), Response::RespOk);
    // The enchanted creature dies: the Aura's trigger is offered.
    ASSERT_EQ(moveByCommand(p, host, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    Server_Card *trigger = offerOn(p);
    ASSERT_NE(trigger, nullptr);
    ServerInfo_Prompt prompt;
    ASSERT_NE(resolveAsking(p, trigger, prompt), 0u);
    int option = -1;
    for (int i = 0; i < prompt.options_size(); ++i) {
        if (prompt.options(i).player_id() == players[1]->getPlayerId()) {
            option = i;
        }
    }
    ASSERT_GE(option, 0) << prompt.ShortDebugString();
    ASSERT_EQ(answer(p, prompt.prompt_id(), unsigned(option)), Response::RespOk);
    ASSERT_NE(grace->getZone(), nullptr);
    EXPECT_EQ(grace->getZone()->getName(), QString(ZoneNames::TABLE)) << "returned from the graveyard";
    EXPECT_EQ(grace->getActiveFace(), QStringLiteral("Test Grave Restraints")) << "Transformed$ True";
    EXPECT_EQ(grace->getEnchantedPlayerId(), players[1]->getPlayerId())
        << "AttachedToPlayer$ ParentTarget: got " << grace->getEnchantedPlayerId() << " want "
        << players[1]->getPlayerId() << " parent card " << (grace->getParentCard() ? "set" : "none");
}

// The pieces this slice leaves manual stay refused.
TEST_F(T8056ZoneMovesSmallSingleEffectPiecesOptionTest, UnhandledMoveOptionsStayManual)
{
    // AttachAfter$: one found card is attached after it enters (T8-505); the host of each of several isn't asked for.
    EXPECT_TRUE(supportedLine(
        QStringLiteral("DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Equipment | "
                       "ChangeNum$ 1 | AttachAfter$ Creature.YouCtrl")));
    EXPECT_FALSE(supportedLine(
        QStringLiteral("DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Equipment | "
                       "ChangeNum$ 2 | AttachAfter$ Creature.YouCtrl")));
    // SacEachValid$: one sacrificed card of each `&` part is picked; a single part asks like the normal pick.
    EXPECT_TRUE(
        supportedLine(QStringLiteral("SP$ Sacrifice | Defined$ Opponent | SacValid$ Creature | SacEachValid$ True")));
    // Destroy$: the arm destroys the pick since #2639; a value that isn't a plain boolean is refused.
    EXPECT_TRUE(
        supportedLine(QStringLiteral("SP$ Sacrifice | ValidTgts$ Opponent | SacValid$ Creature | Destroy$ True")));
    EXPECT_FALSE(
        supportedLine(QStringLiteral("SP$ Sacrifice | ValidTgts$ Opponent | SacValid$ Creature | Destroy$ X")));
    // RaiseCost$ on a Draw: the extra cost is not priced.
    EXPECT_FALSE(supportedLine(QStringLiteral("AB$ Draw | Cost$ 3 T | NumCards$ 3 | RaiseCost$ X")));
    // DestAltSVar$: without the face's SVars the X of the alternative destination can't be worked out.
    EXPECT_FALSE(supportedLine(
        QStringLiteral("SP$ ChangeZone | Origin$ Library | Destination$ Hand | DestinationAlternative$ Battlefield | "
                       "DestAltSVar$ X | ChangeType$ Land.Basic")));
}

} // namespace
