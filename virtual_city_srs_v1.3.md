# Virtual City – Multiplayer Social Simulation Platform

## Software Requirements Specification (SRS)

**Version:** 1.3  
**Status:** Final consolidated requirements baseline  
**Document type:** Functional and preliminary non-functional requirements

------------------------------------------------------------------------

## 1. Project Overview

### 1.1 Project description

The application is a 3D multiplayer virtual city platform. Users create and customize characters, enter virtual cities, explore environments, communicate with other players, visit commercial facilities, participate in sports and entertainment activities, and develop their characters over time.

The product combines:

1.  Social networking and communication.
2.  Virtual city exploration and simulation.
3.  Shopping and virtual commerce.
4.  Multiplayer sports, entertainment, and competitions.
5.  User progression through levels, experience, skills, and achievements.

### 1.2 Objectives

- Provide persistent user accounts and character profiles.
- Support multiple virtual cities with configurable admission rules and capacity.
- Allow users to explore 3D environments on foot and using vehicles.
- Provide location-based public chat and private messaging.
- Provide interactive shops, department stores, restaurants, photo studios, ice rinks, and sports facilities.
- Support individual training and multiplayer activities.
- Track account progression and sport-specific skills.
- Provide an interactive, zoomable city sketch map with facility status.

### 1.3 Requirement status convention

- **Confirmed:** Explicitly requested or approved by the product owner.
- **Recommended:** Proposed functionality that can be accepted, modified, or deferred.
- **TBD:** A decision that remains open and must be resolved before implementation.

------------------------------------------------------------------------

## 2. User Management

### 2.1 Registration and authentication

**Confirmed requirements**

- Users can register an account.
- Users can sign in and sign out.
- Each account has a unique identifier.
- Authentication is required before entering the virtual world.
- After successful sign-in, the user proceeds to character selection.

**Recommended requirements**

- Secure password hashing and account recovery.
- Session management and token expiration.
- Rate limiting and protection against credential abuse.
- Optional email or multi-factor verification.

### 2.2 User profile

Each user profile should contain:

| Attribute            | Description                             |
|:---------------------|:----------------------------------------|
| User ID              | Unique account identifier               |
| Username / nickname  | Public display name                     |
| Account level        | Overall progression level               |
| Experience (EXP)     | Accumulated experience points           |
| Selected character   | Current actor model                     |
| Character appearance | Face, hair, body, clothing, accessories |
| Inventory            | Owned virtual items                     |
| Virtual currency     | In-game balance (recommended)           |
| Sport skills         | Skills for each supported sport         |
| Competitive ranks    | Sport-specific rankings                 |
| Achievements         | Earned accomplishments                  |
| Friends              | Social relationships                    |

### 2.3 Account level and experience

- Each user has an overall level and an experience value.
- Account level can control access to cities and facilities.
- Experience may be awarded for activities, training, competitions, missions, and milestones.
- Level progression rules and EXP formulas are TBD.

------------------------------------------------------------------------

## 3. Character Management

### 3.1 Character selection

**Confirmed requirement:** Character selection occurs immediately after successful sign-in and before city selection.

The initial actor selection contains six predefined models:

- Three male actor models.
- Three female actor models.

### 3.2 Character customization

**Confirmed requirement:** Users can customize both character appearance and clothing.

Recommended customization categories:

| Category    | Options                              |
|:------------|:-------------------------------------|
| Face        | Eyes, nose, mouth, facial appearance |
| Hair        | Hairstyle and hair color             |
| Body        | Body proportions and appearance      |
| Clothing    | Shirts, trousers, dresses, jackets   |
| Footwear    | Shoes and other footwear             |
| Accessories | Glasses, hats, bags, jewelry         |

### 3.3 Character switching

**Confirmed requirement:** Users can change their actor model at any time, including while inside a city.

Rules:

- Character switching must not reset account level, EXP, inventory, or achievements.
- The character change must be synchronized to other players.
- Switching should preserve the user’s current location.
- The system should safely transition from incompatible activities or animations before switching.
- Character appearance must persist between sessions.

### 3.4 Character animation and identity

Recommended animation set:

- Idle, walking, running, jumping, sitting, and standing.
- Greeting, waving, laughing, and dancing.
- Sport-specific animations and gestures.

Other players may see the user’s nickname and account level above or near the character.

### 3.5 Character data separation

Recommended separation:

- **Persistent character data:** actor model, face, hair, body, clothing, accessories.
- **Real-time character state:** position, rotation, movement, animation, and current activity.

The complete appearance configuration should not need to be retransmitted for every movement update.

------------------------------------------------------------------------

## 4. Virtual City Management

### 4.1 City model

The application consists of multiple virtual cities. Each city has its own configurable:

- Maximum concurrent user capacity.
- Minimum account-level requirement.
- Environment and map.
- Buildings and facilities.
- Roads, walkways, and bridges.
- Interaction and non-interaction areas.

### 4.2 City admission

Example configuration:

| City   | Maximum concurrent users | Minimum account level |
|:-------|-------------------------:|----------------------:|
| City A |                      300 |                     3 |
| City B |                      500 |                     0 |

These values are examples, not fixed global limits.

Admission rules:

1.  The user must be authenticated.
2.  The user must have selected a character.
3.  The user must satisfy the city’s minimum-level requirement.
4.  The city must have available capacity.
5.  The server must validate admission and reserve a session slot.

### 4.3 City navigation

**Confirmed requirements**

- Users can navigate the virtual city in a style similar to a Counter-Strike-style 3D multiplayer game (camera perspective TBD).
- Users can walk.
- Users can use cars to move between areas.
- Walkways, roads, and bridges are part of the city environment.

**Recommended requirements**

- Running, jumping, sitting, and other contextual movement.
- Collision detection and building entry/exit.
- Vehicle entry, exit, and passenger rules.
- Navigation destinations and route guidance.
- Server-authoritative validation of movement and important interactions.

### 4.4 City facilities

Confirmed facilities:

1.  Clothes shops.
2.  Shoes shops.
3.  Department stores.
4.  Restaurants.
5.  Photo studios.
6.  Ice rinks.
7.  Sports centers.
8.  Bridges.
9.  Roads and walkways.

Recommended future facilities:

- Concert and event center.
- Cinema.
- Amusement park.
- Residential apartments.
- Beach and resort.
- Arcade center.

### 4.5 Interaction areas

The city contains two area types:

**Interaction area** - Public chat is available. - Users can communicate with other users in the permitted area. - Other configured interactions may be available.

**Non-interaction area** - Public and private chat are unavailable. - Users can continue navigating the environment. - Other permissions are configurable independently.

The server must determine chat permission from the user’s current area.

------------------------------------------------------------------------

## 5. Communication and Social System

### 5.1 Public chat

- Users can communicate with other users in the same designated location.
- Public chat supports one-to-many communication (1:N).
- Public chat availability depends on the area’s interaction configuration.
- Facility-specific chat rooms are supported.

### 5.2 Private chat

- Users can communicate privately with another user (1:1).
- Private messages are scoped to the same permitted interaction area, subject to account and privacy rules. Cross-area messaging is an optional future decision.
- Users can initiate conversations with other players.

### 5.3 Room chat

Recommended functionality:

- Dedicated chat rooms for restaurants, eating rooms, waiting rooms, and competitions.
- Only authorized participants can join restricted room conversations.
- Room chat is available while the user is a member of the room.

### 5.4 Recommended social features

- Friends list and friend invitations.
- Online/offline status.
- Player profiles.
- Blocking and muting.
- Reporting inappropriate behavior.
- Notifications for invitations and activity events.
- Group chat and clubs.

------------------------------------------------------------------------

## 6. Shop and Department Store System

### 6.1 Shop categories

Confirmed shop categories:

- Normal shops.
- Department stores.

Normal shop types include:

- Clothes shops.
- Shoes shops.

### 6.2 Shop requirements

Each shop can define:

- Maximum concurrent user capacity.
- Minimum user-level requirement.
- Product catalog.
- Purchase limits.
- Public chat for users in the same shop.
- Private chat between users.

Users can:

- Enter shops subject to admission rules.
- Browse products.
- Purchase available products or materials, subject to configured limits.
- Communicate with other users in the same shop.
- View product information.

### 6.3 Department stores

Department stores contain more products and product categories than normal shops.

Recommended features:

- Multiple product departments.
- Product search and filtering.
- Product inventory and availability.
- Special offers and recommendations.

### 6.4 Product ownership

Recommended requirements:

- Purchased virtual products are stored in the user’s inventory.
- Clothing and shoes can be equipped by the character.
- Product ownership persists between sessions.
- Purchase limits and eligibility are validated by the server.
- Virtual currency can be used for purchases, if the economy system is adopted.

------------------------------------------------------------------------

## 7. Restaurant System

### 7.1 Restaurant functionality

Users can:

- Enter restaurants.
- Chat with other users in the restaurant.
- Browse food menus.
- Order food.
- Reserve an eating room.
- Enter an eating room when authorized.

### 7.2 Eating room reservation

Each eating room has:

- Room identifier.
- Maximum seating capacity.
- Reservation owner (booker).
- Reservation duration or eating time limit.
- Current participants.
- Admission permissions.

Rules:

1.  Users can reserve an eating room, subject to level and availability restrictions.
2.  Each room has limited capacity.
3.  The reservation owner controls admission.
4.  Other users must be accepted by the owner before entering.
5.  All users inside the same eating room can chat.
6.  Reservations have an eating time limit.
7.  Food ordering and room reservation may have user-level restrictions.

### 7.3 Recommended restaurant features

- Food menu and item details.
- Food ordering and cancellation.
- Order status.
- Delivery of ordered food to the reserved room.
- Reservation expiration and cleanup.
- Room invitation notifications.
- Restaurant ratings and feedback.

------------------------------------------------------------------------

## 8. Photo Studio System

### 8.1 Photo studio functionality

Users can:

- Enter a photo studio.
- Take photographs.
- View other users’ photographs.
- Rate other users’ photographs.
- Upload feedback.
- Chat with other users in the studio.

### 8.2 Photo exhibition

The photo studio includes a photo exhibition area.

Recommended features:

- Public photo galleries.
- User-created exhibitions.
- Photo categories.
- Ratings, comments, and feedback.
- Featured photographs.
- Exhibition rankings.

Privacy, content moderation, and image-retention rules are TBD.

------------------------------------------------------------------------

## 9. Ice Rink System

### 9.1 General functionality

Users can:

- Enter and navigate the ice rink.
- Chat with other players.
- Practice skating individually.
- Participate in an artistic figure-skating competition with a partner.
- Browse a list of available players.
- Select a partner based on level.

### 9.2 Individual training

Users can train independently. Training updates the user’s skating skill.

Recommended skating attributes:

| Skill                | Description                    |
|:---------------------|:-------------------------------|
| Basic skating        | Balance and movement           |
| Speed                | Skating speed                  |
| Control              | Turning and stopping           |
| Jumping              | Jump performance               |
| Spinning             | Spin performance               |
| Pair coordination    | Synchronization with a partner |
| Artistic performance | Overall presentation           |

### 9.3 Partner selection

- The application displays a list of available players.
- Users can filter or select partners based on level.
- A user can invite another player to become a competition partner.
- The invited player must accept before the pair is confirmed.
- Partner compatibility may be considered.

### 9.4 Waiting room

- A waiting room is available before competitions.
- Players in the same waiting room can chat.
- Participants can prepare before the competition.
- Partner confirmation is required.
- Waiting room capacity can be configured.

### 9.5 Artistic skating competition

Recommended features:

- Two-player performances.
- Beginner, Intermediate, and Advanced categories.
- Scheduled and instant competitions.
- Performance scoring.
- Judge scoring.
- Optional audience voting.
- Competition rankings.
- Rewards and achievements.
- Spectator mode.

------------------------------------------------------------------------

## 10. Sports Center System

### 10.1 Overview

The Sports Center contains nine selected sports and activity facilities:

1.  Basketball.
2.  Fitness gym.
3.  Tennis.
4.  Badminton.
5.  Bowling.
6.  Swimming.
7.  Volleyball.
8.  Table tennis.
9.  Boxing.

Each facility should support configurable capacity, level restrictions, player discovery, training, and appropriate competitive activities.

### 10.2 Common Sports Center requirements

Recommended common functionality:

- Facility capacity and admission rules.
- Player directory.
- Partner and opponent selection.
- Team formation where applicable.
- Public chat and private chat where appropriate.
- Waiting rooms.
- Individual and group training.
- Sport-specific skill progression.
- Matchmaking.
- Competitions and tournaments.
- Results and scoring.
- Rankings and rewards.
- Spectator mode where appropriate.
- Court, lane, or activity reservations where appropriate.

### 10.3 Basketball

Game modes:

- 1v1.
- 2v2.
- 3v3.
- 5v5.

Training:

- Shooting.
- Dribbling.
- Passing.
- Defense.

Skills:

- Shooting.
- Dribbling.
- Passing.
- Defense.
- Speed.

Recommended features:

- Team formation.
- Matchmaking.
- Friendly matches.
- Tournaments.
- Spectator mode.
- Free-throw challenges.

### 10.4 Fitness gym

Facilities:

- Treadmills.
- Dumbbells.
- Weights.
- Exercise machines.

Activities:

- Individual workouts.
- Group workouts.
- Training missions.
- Strength challenges.
- Endurance challenges.

Skills:

- Strength.
- Endurance.
- Flexibility.

Recommended feature: A personal trainer system where experienced users can organize training sessions for other players.

### 10.5 Tennis

Game modes:

- Singles.
- Doubles.

Training:

- Serving.
- Accuracy.
- Movement.
- Control.

Skills:

- Serving.
- Accuracy.
- Speed.
- Control.

Recommended features:

- Partner selection.
- Friendly and ranked matches.
- Tournaments.
- Tennis club membership.
- Court reservations.

### 10.6 Badminton

Game modes:

- Singles.
- Doubles.

Training:

- Smash.
- Drop shots.
- Footwork.
- Accuracy.

Skills:

- Smash.
- Speed.
- Accuracy.
- Defense.

Recommended features:

- Partner selection.
- Waiting room.
- Player matchmaking.
- Competitive tournaments.

### 10.7 Bowling

Game modes:

- Individual.
- Group.

Recommended lane capacity: Up to four players per lane, configurable by the operator.

Training:

- Aiming.
- Throwing control.
- Consistency.

Skills:

- Accuracy.
- Power.
- Consistency.

Recommended features:

- Shared scoreboards.
- Friendly competitions.
- Bowling tournaments.
- Personal records.

### 10.8 Swimming

Game modes:

- Individual.
- Relay.

Training:

- Swimming techniques.
- Speed.
- Endurance.

Skills:

- Speed.
- Endurance.
- Technique.

Recommended features:

- 25-meter races.
- 50-meter races.
- Relay competitions.
- Group activities.

### 10.9 Volleyball

Game modes:

- 2v2.
- 3v3.
- 6v6.

Training:

- Serving.
- Blocking.
- Spiking.
- Passing.

Skills:

- Jumping.
- Serving.
- Blocking.
- Accuracy.

Recommended features:

- Team formation.
- Competitive matches.
- Tournaments.
- Beach volleyball as a future variant.

### 10.10 Table tennis

Game modes:

- Singles.
- Doubles.

Training:

- Spin.
- Speed.
- Accuracy.
- Reaction.

Skills:

- Reaction.
- Spin.
- Accuracy.
- Control.

Recommended features:

- Table reservations.
- Quick matches.
- Player challenges.
- Rankings.

### 10.11 Boxing

Game modes:

- Individual training.
- 1v1 sparring.

Training:

- Punching bag.
- Speed bag.
- Footwork.
- Combination practice.

Skills:

- Speed.
- Stamina.
- Defense.
- Technique.

Recommended features:

- Non-contact training mode.
- Boxing tournaments.
- Spectator area.
- Gym chat.

### 10.12 Common activity workflow

1.  Enter a sports facility.
2.  Select an activity.
3.  Find partners, teammates, or opponents.
4.  Enter a waiting room if required.
5.  Confirm participants.
6.  Execute the activity or competition.
7.  Calculate results.
8.  Update skills, EXP, and rankings.
9.  Award achievements and rewards.

------------------------------------------------------------------------

## 11. Activity Management System

### 11.1 Purpose

A reusable Activity Management System is recommended so common functionality does not need to be independently implemented for every sport or facility.

### 11.2 Shared modules

- Facility management.
- Player management and directory.
- Partner selection.
- Team formation.
- Training management.
- Skill calculation.
- Waiting room management.
- Matchmaking.
- Competition management.
- Result calculation.
- Ranking management.
- Reward management.
- Spectator management.

### 11.3 Activity instances

Each facility can contain multiple activity instances.

Examples:

- Basketball facility: multiple basketball matches.
- Tennis facility: multiple tennis courts.
- Bowling facility: multiple bowling lanes.
- Ice rink: training areas and competition instances.

A facility’s overall visitor capacity is separate from the participant limit of each individual activity instance.

------------------------------------------------------------------------

## 12. Progression, Skills, and Achievements

The system should distinguish four progression concepts:

| Type             | Description                           |
|:-----------------|:--------------------------------------|
| Account level    | Overall user progression              |
| Experience       | Accumulated account EXP               |
| Sport skill      | Ability in an individual sport        |
| Competitive rank | Ranking within a sport or competition |

Recommended rules:

- Training can improve sport-specific skills.
- Competition results can affect competitive rankings.
- Participation and achievements can award EXP.
- Skill progression should be stored independently for each sport.
- Winning should not be the only way to earn experience.
- Progression formulas and reward balancing are TBD.

------------------------------------------------------------------------

## 13. Virtual Economy and Inventory

This section is recommended and requires product-owner approval.

### 13.1 Virtual currency

- Users may have virtual currency balances.
- Currency may be earned through activities and rewards.
- Currency may be spent on virtual products.
- Transactions must be recorded.
- Purchases must be validated by the server.

### 13.2 Inventory

Potential inventory items:

- Clothes.
- Shoes.
- Accessories.
- Cosmetic items.
- Other virtual products.

### 13.3 Ownership

- Purchased products belong to the user’s account.
- Product ownership persists between sessions.
- Users can equip and unequip owned items.
- Eligibility and purchase limits are validated by the server.

------------------------------------------------------------------------

## 14. Additional Social and Community Features

Recommended features:

- Friend management.
- Friend invitations.
- Online presence.
- Private messaging.
- Group chat.
- Player profiles.
- User blocking and reporting.
- Activity invitations.
- Group formation.
- Clubs and communities.
- Notifications.

------------------------------------------------------------------------

## 15. Additional City Facilities

These are future expansion ideas, not confirmed initial requirements.

| Facility       | Proposed features                 |
|:---------------|:----------------------------------|
| Concert center | Virtual concerts and performances |
| Amusement park | Rides and multiplayer attractions |
| Beach resort   | Beach activities and volleyball   |
| Cinema         | Shared movie rooms                |
| Apartments     | Virtual homes and decorations     |
| Arcade center  | Mini-games and challenges         |

------------------------------------------------------------------------

## 16. Interactive City Sketch Map System

### 16.1 Overview

The application shall provide an interactive hierarchical sketch map. Users can view the city layout, identify facilities, inspect facility status, and navigate the virtual environment.

The map supports zooming, panning, selection, and multiple levels of detail.

### 16.2 Map hierarchy

**Level 1 – City overview**

Displays:

- Entire city layout.
- Buildings and facilities.
- Roads and walkways.
- Bridges.
- Parks and public spaces.
- User’s current location.

**Level 2 – Facility overview**

Displays:

- Shops.
- Department stores.
- Restaurants.
- Photo studios.
- Ice rinks.
- Sports centers.
- Other configured facilities.

**Level 3 – Facility sections**

Displays relevant internal sections, such as:

- Individual shops.
- Restaurant sections and eating rooms.
- Basketball courts.
- Tennis courts.
- Swimming pools.
- Bowling lanes.
- Ice skating areas.

**Level 4 – Activity locations**

Displays specific locations or instances, such as:

- Individual activity instances.
- Reserved rooms.
- Competition areas.
- Specific courts, lanes, and tables.

### 16.3 Map navigation

Users can:

- View the complete city.
- Zoom in.
- Zoom out.
- Pan in all directions.
- Select buildings and facilities.
- Display facility information.
- Navigate between map hierarchy levels.
- Return to the city overview.
- Display their current location.
- Select navigation destinations.

### 16.4 City and facility status

The map should display relevant status information:

| Status               | Information                             |
|:---------------------|:----------------------------------------|
| Availability         | Available, full, closed, or unavailable |
| Occupancy            | Current users / maximum capacity        |
| Level restriction    | Required minimum user level             |
| Interaction area     | Chat-enabled location                   |
| Non-interaction area | Chat-disabled location                  |
| User location        | Current player position                 |
| Activity status      | Active competitions and activities      |

Example occupancy values:

- Basketball: 45/60.
- Restaurant: 12/30.
- Ice rink: 25/50.

These values are illustrative.

### 16.5 Facility information

Selecting a facility should display:

- Facility name.
- Facility category.
- Current occupancy.
- Maximum capacity.
- Required user level.
- Current activity status.
- Available services.
- Navigation destination.

Users should be able to initiate in-game navigation to an accessible destination.

### 16.6 Map synchronization

- Current player location should reflect the game world.
- Facility occupancy should reflect server-side information.
- Availability should update when capacity or operating status changes.
- Map information must respect user permissions.
- Status update frequency and acceptable delay are TBD.

### 16.7 Additional map features

Recommended:

- Search facilities by name or category.
- Filter facilities by type.
- Highlight interaction areas.
- Display nearby players where permitted.
- Show active competitions.
- Show opening hours if applicable.
- Provide route guidance.
- Provide a small gameplay minimap in addition to the full-screen city map.

### 16.8 Map acceptance criteria

1.  Users can view the complete city.
2.  Users can zoom in and out.
3.  Users can pan across the map.
4.  Users can select a facility.
5.  Users can inspect facility information.
6.  Users can navigate between map levels.
7.  Users can see their current location.
8.  Users can see facility capacity and availability.
9.  Map information updates when relevant server-side status changes.
10. Selecting an accessible facility can initiate in-game navigation.

------------------------------------------------------------------------

## 17. Preliminary System Architecture

### 17.1 Client application

Responsibilities:

- 3D rendering.
- Character control.
- Camera control.
- Environment interaction.
- User interface.
- Audio.
- Real-time networking.
- City map and minimap.
- Facility and activity interfaces.

### 17.2 Backend services

Recommended logical services:

- Authentication.
- User profile.
- Character data.
- City admission and capacity.
- City state.
- Chat and messaging.
- Facility management.
- Activity management.
- Matchmaking.
- Reservations.
- Inventory and economy.
- Progression and rankings.
- Notifications.

### 17.3 Real-time infrastructure

Responsibilities:

- City multiplayer sessions.
- Player position and movement synchronization.
- Character state synchronization.
- Chat delivery.
- Activity instance communication.
- Presence and occupancy updates.

### 17.4 Data storage

Persistent data includes:

- User accounts.
- User profiles.
- Account levels and EXP.
- Character models and customization.
- Inventory and product ownership.
- Facilities and configuration.
- Reservations.
- Activity records.
- Sport skills.
- Competition results.
- Rankings and achievements.
- Currency transactions, if implemented.

### 17.5 City and activity separation

Recommended logical organization:

- City management.
  - City A.
  - City B.
  - City C.

Each city contains:

- Roads and bridges.
- Buildings.
- Shops.
- Restaurants.
- Sports center.
- Ice rink.
- Interaction zones.

Each facility can contain:

- Capacity and admission rules.
- Player list.
- Chat.
- Activity instances.
- Waiting rooms.

The city environment and individual competition instances should be managed separately.

------------------------------------------------------------------------

## 18. Non-functional Requirements

These are recommended quality requirements. Numeric targets require confirmation.

### 18.1 Performance

- Maintain responsive character movement.
- Minimize synchronization delays.
- Avoid unnecessary network traffic.
- Optimize 3D assets and environment rendering.
- Support configurable city and facility capacity.

### 18.2 Scalability

- Support multiple independent cities.
- Allow additional city instances to be deployed.
- Support independent activity instances.
- Allow capacity to increase without redesigning the whole application.

### 18.3 Reliability

- Handle unexpected client disconnections.
- Recover user account and character state.
- Maintain authoritative activity results.
- Prevent duplicate purchases and reservations.
- Recover or clean up abandoned activity sessions.

### 18.4 Security

- Secure authentication and password storage.
- Validate permissions on the server.
- Validate purchases and important game-state changes on the server.
- Apply rate limits to communication endpoints.
- Protect private rooms and messages.
- Provide moderation and reporting mechanisms.
- Protect against manipulated client-side game state.

### 18.5 Data persistence

The following information must persist between sessions:

- Account data.
- User level and EXP.
- Character model and appearance.
- Inventory and purchases.
- Sport skills.
- Competition results.
- Achievements.
- Reservations and transactions.

------------------------------------------------------------------------

## 19. Testing and Acceptance Criteria

| ID     | Test                    | Expected result                                 |
|:-------|:------------------------|:------------------------------------------------|
| AT-001 | Registration            | Account is created successfully                 |
| AT-002 | Login                   | User proceeds to character selection            |
| AT-003 | Character selection     | User can select one of six models               |
| AT-004 | Character customization | Appearance changes are saved                    |
| AT-005 | Character switching     | Model can be changed inside a city              |
| AT-006 | City admission          | Level and capacity restrictions are enforced    |
| AT-007 | City navigation         | Character movement is synchronized              |
| AT-008 | Interaction area        | Public chat is available                        |
| AT-009 | Non-interaction area    | Public chat is unavailable                      |
| AT-010 | Shop                    | Product and purchase restrictions work          |
| AT-011 | Restaurant              | Reservation and owner approval work             |
| AT-012 | Photo studio            | Photos, ratings, and feedback work              |
| AT-013 | Ice rink training       | Training updates skating skills                 |
| AT-014 | Ice rink competition    | Two players can participate together            |
| AT-015 | Sports facility         | Users can enter permitted activities            |
| AT-016 | Matchmaking             | Eligible players can be matched                 |
| AT-017 | Competition             | Results are calculated and stored               |
| AT-018 | Progression             | EXP and skills update correctly                 |
| AT-019 | Inventory               | Purchased items persist                         |
| AT-020 | City map                | Zoom, pan, selection, and hierarchy work        |
| AT-021 | Map status              | Occupancy and availability reflect server state |
| AT-022 | Disconnection           | Session recovery follows defined rules          |

------------------------------------------------------------------------

## 20. Recommended Development Roadmap

### Phase 1 – Core platform

- Registration and login.
- User profile.
- Account level and EXP.
- Character selection.
- Character customization.
- Basic 3D city.
- Character movement.
- City admission and capacity management.

### Phase 2 – Multiplayer and communication

- Real-time player synchronization.
- Location-based public chat.
- Private chat.
- Interaction-area configuration.
- Player directory.
- Friend management.

### Phase 3 – City map and commercial facilities

- Interactive city sketch map.
- Zoom and pan.
- Facility selection and status.
- Clothes shop.
- Shoes shop.
- Department store.
- Product catalog and inventory.
- Restaurant.
- Food ordering.
- Eating room reservations.

### Phase 4 – Entertainment facilities

- Photo studio.
- Photo exhibition.
- Ice rink.
- Individual skating training.
- Partner selection.
- Artistic skating competitions.

### Phase 5 – Sports Center

- Basketball.
- Fitness gym.
- Tennis.
- Badminton.
- Bowling.
- Swimming.
- Volleyball.
- Table tennis.
- Boxing.

### Phase 6 – Advanced gameplay

- Matchmaking.
- Tournaments.
- Leaderboards.
- Spectator mode.
- Clubs.
- Achievements.
- Daily missions.
- Seasonal events.

### Phase 7 – Expansion and optimization

- Additional cities.
- Additional facilities.
- Infrastructure scaling.
- Performance optimization.
- Advanced security.
- Operational monitoring.

------------------------------------------------------------------------

## 21. Open Technical Decisions

The functional scope is consolidated, but these technical decisions remain open.

| Topic               | Decision required                                       |
|:--------------------|:--------------------------------------------------------|
| Client platform     | Windows and Linux confirmed; versions TBD               |
| Game engine         | Unity, Unreal Engine, or another engine                 |
| Camera              | First-person, third-person, or selectable               |
| Visual style        | Realistic, semi-realistic, or stylized                  |
| Backend             | Programming language and framework                      |
| Networking          | TLS required; transport and synchronization details TBD |
| Database            | Relational and/or NoSQL                                 |
| Voice communication | Text chat only or voice chat too                        |
| City capacity       | Final concurrent-user targets                           |
| City geography      | World size and number of buildings                      |
| Movement            | Walking, running, cars, and other transport             |
| Virtual economy     | Currency, pricing, and payment rules                    |
| Character design    | Final 3D models and animation assets                    |
| Sport simulation    | Arcade-style or realistic simulation                    |
| Deployment          | Cloud, dedicated servers, or hybrid                     |
| Budget              | Development and operating budget                        |

------------------------------------------------------------------------

## 22. Cross-platform Deployment Requirements

### 22.1 Mandatory platform and security constraints

| ID       | Requirement                                                                | Status                                  |
|----------|----------------------------------------------------------------------------|-----------------------------------------|
| TECH-001 | Client supports Windows and Linux                                          | Confirmed                               |
| TECH-002 | Game server supports Windows and Ubuntu Linux                              | Confirmed                               |
| TECH-003 | Application operates over unstable 3G networks                             | Confirmed                               |
| TECH-004 | All client-server communications use TLS encryption (modern SSL successor) | Confirmed                               |
| TECH-005 | Automatic reconnection and session recovery                                | Required for unstable-network operation |
| TECH-006 | Bandwidth optimization and state resynchronization                         | Required for unstable-network operation |
| TECH-007 | Centralized web-based server monitoring                                    | Confirmed                               |
| TECH-008 | Shared cross-platform server codebase                                      | Recommended                             |

Support mixed Windows and Ubuntu server deployments. Exact OS versions, CPU architectures, packaging and service installation requirements are TBD. Recommend Windows Service and systemd integration, common configuration formats, graceful shutdown and consistent logging. Build and test the server on both platforms.

## 23. Unstable 3G Networking and Security

### 23.1 Network architecture

Recommend TCP + TLS 1.3 for persistent gameplay and chat connections, and HTTPS for authentication, profile operations, purchases, reservations and asset downloads. TLS 1.2 compatibility is optional; obsolete SSL protocols must not be used. Validate certificates and hostnames. TCP is a recommendation, not a confirmed transport restriction.

Use a gateway for authentication, session management, reconnection and routing to city and activity services. Separate latency-sensitive traffic from bulk downloads and transactional traffic where appropriate. TCP head-of-line blocking remains a limitation; separate connections and bounded application queues mitigate but do not eliminate it.

### 23.2 Proposed network test profiles

These are engineering test targets, not guaranteed 3G characteristics or measured results.

| Parameter    |   Normal |     Poor |   Severe |
|--------------|---------:|---------:|---------:|
| Download     |   2 Mbps | 512 Kbps | 128 Kbps |
| Upload       | 512 Kbps | 128 Kbps |  64 Kbps |
| RTT          |   150 ms |   400 ms | 1,000 ms |
| Packet loss  |       1% |       5% |      10% |
| Jitter       |    30 ms |   100 ms |   300 ms |
| Interruption |    1–3 s |   5–15 s |  30–60 s |

### 23.3 Connection recovery and synchronization

- Detect failures using heartbeats and timeouts; display network quality and reconnecting state.
- Reconnect automatically using bounded exponential backoff with jitter and resume authenticated sessions using secure, expiring session credentials.
- Restore authoritative city, character, facility and activity state from snapshots or deltas; reconcile local prediction with server state.
- Define configurable grace periods for city slots, reservations and matches. Revalidate permissions and capacity when a session expires.
- Prevent duplicate purchases, reservations, rewards and competition results using idempotent operations and server-side validation.
- Use client-side prediction, interpolation, interest management, compact serialization, delta updates, adaptive update rates and bounded queues.
- Coalesce obsolete movement updates before sending; do not discard reliable transactions.
- Cache and compress assets; support resumable downloads and avoid bulk downloads during active gameplay.
- Keep the local interface responsive during interruptions. Pause, recover or terminate competitive activities according to defined fairness rules; do not promise uninterrupted real-time play under severe conditions.

### 23.4 Proposed synchronization and bandwidth targets

| Data                             | Initial update policy           |
|----------------------------------|---------------------------------|
| Nearby movement                  | 5–10 Hz                         |
| Distant movement                 | 1–2 Hz                          |
| Appearance, chat, inventory, EXP | On change/event                 |
| Facility and map status          | On change or every 5–10 seconds |
| Sports gameplay                  | Adaptive 10–20 Hz               |

Proposed combined per-client traffic budgets, excluding asset downloads: idle 10 Kbps; chat 15 Kbps; city navigation 50 Kbps; busy facility 80 Kbps; sports 120 Kbps. Validate measured wire traffic and directional limits; reduce update rates when uplink capacity is insufficient.

Recommend latency-tolerant casual sports mechanics. Bowling, gym, shopping and chat are naturally tolerant; basketball, volleyball, boxing and racket sports need particular attention to fairness, latency and synchronization. Final simulation mechanics remain TBD.

## 24. Server Monitoring and Web Administration

### 24.1 Monitoring dashboard (mandatory)

Provide a centralized browser-based dashboard covering Windows and Ubuntu servers, game services, cities, facilities and activity instances. Display live or near-real-time status, historical charts, filters, server drill-down, timestamps and stale-data indicators. Dashboard values must come from actual server telemetry.

| Category      | Metrics and status                                                                                                                                                                                                                                |
|---------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| Host          | Server ID, OS/version, uptime, CPU/core/thread utilization, RAM, disk capacity and I/O, network throughput/interface status, process/thread/socket counts, GPU and temperature where supported                                                    |
| Game services | Online/offline, version, connections, capacity, authenticated sessions, connection/disconnection rate, reconnect success, tick rate, processing time, worker utilization, queue length, database health, errors, TLS failures, application memory |
| Network       | RTT min/mean/max and P50/P95/P99, jitter, estimated loss/retransmissions, per-client and total bandwidth, timeouts, disconnect frequency, reconnect duration, failed recovery, pending outgoing data, quality classification                      |
| Cities        | Online/offline/maintenance, current and maximum users, minimum level, facility occupancy, vehicles, active activities and competitions, chat statistics, admission failures, simulation processing time                                           |
| Facilities    | Occupancy, capacity, admission status, purchases, restaurant reservations and orders, photo uploads/exhibitions, skating pairs and competitions, sports matches, waiting rooms, occupied courts and lanes                                         |

Collect telemetry with low overhead and bounded retention. Avoid exposing private chat contents or sensitive account data in ordinary monitoring. Mark unsupported hardware metrics as unavailable rather than fabricating values.

### 24.2 Web administration (recommended)

Provide authorized administrators with management functions for servers (start/stop/restart/maintenance), cities (create/enable/disable/capacity/level), facilities (configuration/capacity), users and sessions (search/suspend/ban/disconnect), actor models, shop products and limits, restaurant menus and reservations, sports rules and tournaments, announcements, logs and approved configuration. Record all administrative actions. Remote service control must use narrowly scoped permissions and confirmation for destructive actions.

### 24.3 Alerts (recommended)

| Condition             | Example configurable threshold     |
|-----------------------|------------------------------------|
| CPU                   | Above 90% for 5 minutes            |
| RAM                   | Above 85%                          |
| Disk                  | Above 90%                          |
| Server unavailable    | Heartbeat timeout                  |
| City capacity         | Above 95%                          |
| Network latency       | P95 above 500 ms                   |
| Disconnections/errors | Above configured baseline          |
| Database              | Connection unavailable             |
| TLS certificate       | Less than 30 days until expiration |

Support dashboard alerts and optionally email, Telegram or webhooks. Thresholds, alert suppression and retention are TBD.

### 24.4 Administration security

Require HTTPS, separate administrator authentication, role-based access, read-only monitoring roles, server-side authorization, audit logs, restricted sensitive information and confirmation for destructive operations. Recommend MFA. Keep monitoring endpoints private or authenticated; do not expose unrestricted service-control interfaces.

### 24.5 Recommended implementation stack

| Component                 | Candidate technology                                                    |
|---------------------------|-------------------------------------------------------------------------|
| Client                    | Unity / C#                                                              |
| Cross-platform server     | C++20/23, CMake, Boost.Asio, OpenSSL                                    |
| Serialization             | Protocol Buffers or FlatBuffers                                         |
| Database                  | PostgreSQL                                                              |
| Session cache             | Redis                                                                   |
| Monitoring API            | FastAPI or Node.js                                                      |
| Web frontend              | React / TypeScript, Apache ECharts                                      |
| Metrics                   | Prometheus, Windows Exporter, Node Exporter, custom application metrics |
| Infrastructure dashboards | Grafana                                                                 |
| Alerts                    | Alertmanager                                                            |
| Logs                      | Grafana Loki                                                            |
| Web transport             | HTTPS / secure WebSocket                                                |

These technologies are candidates, not mandatory selections. A custom game dashboard can complement Grafana infrastructure dashboards.

## 25. Additional Acceptance Criteria and Roadmap Updates

| ID     | Test               | Expected result                                                                                  |
|--------|--------------------|--------------------------------------------------------------------------------------------------|
| AT-023 | Client portability | Client runs on supported Windows and Linux versions                                              |
| AT-024 | Server portability | Same server functionality runs on Windows and Ubuntu                                             |
| AT-025 | TLS                | Valid encrypted connections succeed; invalid certificates are rejected                           |
| AT-026 | 3G simulation      | Test normal, poor and severe profiles; UI stays responsive and degradation follows defined rules |
| AT-027 | Reconnection       | Temporary interruption resumes eligible sessions and reconciles state                            |
| AT-028 | Transaction retry  | Repeated requests do not duplicate purchases, reservations or rewards                            |
| AT-029 | Monitoring         | Dashboard displays actual host, game, network and city metrics for both server OSs               |
| AT-030 | Monitoring outage  | Missing or stale telemetry is clearly identified                                                 |
| AT-031 | Admin permissions  | Unauthorized users cannot access monitoring or privileged actions                                |
| AT-032 | Alerts             | Configured threshold violations generate alerts if alerting is implemented                       |

Integrate cross-platform builds, TLS and network impairment testing into Phase 1; session recovery and bandwidth optimization into Phase 2; city and facility telemetry into Phases 1–5; and operational dashboards, alerts and administration into the relevant deployment phases. Monitoring must be available before production deployment. Final measurable performance and capacity targets require benchmarking.

------------------------------------------------------------------------

## 26. Final Product Vision

The final product is a persistent 3D multiplayer virtual city where users can:

1.  Register and create an account.
2.  Select and customize a virtual character.
3.  Enter cities according to level and capacity restrictions.
4.  Explore the city by walking or using vehicles.
5.  View city status through a hierarchical, zoomable sketch map.
6.  Meet other users and communicate through location-based chat.
7.  Visit shops and purchase virtual products.
8.  Visit restaurants, order food, and reserve eating rooms.
9.  Take photographs and participate in photo exhibitions.
10. Train skating skills and compete in artistic figure skating.
11. Visit nine different sports facilities.
12. Participate in individual and multiplayer activities.
13. Develop account levels and sport-specific skills.
14. Build friendships and participate in communities.
15. Earn achievements, experience, and virtual rewards.

**Core product concept:** A multiplayer virtual city combining social networking, character simulation, shopping, sports, entertainment, and competitive activities in one persistent 3D world.
