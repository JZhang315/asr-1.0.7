namespace Arena.Client.Portal;

// JSON bodies of the player portal (docs/portal-api.md). Times are Unix milliseconds.

public sealed record PortalAd(long Id, string Type, string Title, string Text, string Image);
public sealed record PortalNews(long Id, string Title, string Body, string Image, bool Pinned, long PublishMs);

/// <summary>Everything the start sequence shows: image ads, then news, then the main page with the text ads.</summary>
public sealed record PortalHome(List<PortalAd> ImageAds, List<PortalAd> TextAds, List<PortalNews> News);

public sealed record PortalAccount(
    long Id, string Username, string Nickname, string Email, string Birthday, bool Admin, long Coins, long Logins, long Streak, long BestStreak,
    long Wins, long Losses, long Battles, long Kills, long Deaths, long CreatedMs, long LastLoginMs);

/// <summary>What the administrator currently pays for each occasion.</summary>
public sealed record PortalRewardOffer(
    bool RandomLogin, long RandomLoginMin, long RandomLoginMax, bool Birthday, long BirthdayAmount, bool Winner, long WinnerAmount, bool Streak, long StreakAmount, int StreakDays);

public sealed record PortalReward(long Id, string Kind, long Amount, long Balance, long AtMs, string Day);
public sealed record PortalMe(PortalAccount Account, Dictionary<string, long> RewardsByKind, PortalRewardOffer Offer, List<PortalReward> NewRewards);
public sealed record PortalLogin(long AtMs, string Source, string Ip);

public sealed record PortalRelease(long Id, string Platform, string Version, string Notes, bool Mandatory, long CreatedMs, string FileName, long Size, string Sha256, string Url);
public sealed record PortalUpdate(bool UpdateAvailable, PortalRelease? Release);
public sealed record PortalFile(long Id, string Name, long Size, long CreatedMs, string Url);
public sealed record PortalFeedback(long Id, string Category, string Title, string Message, string Status, string Reply, long RepliedMs, long CreatedMs);

public sealed record PortalPage<T>(List<T> Items, long Total);
public sealed record PortalList<T>(List<T> Items);
