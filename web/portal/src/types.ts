// JSON of the portal API (docs/portal-api.md). Times are Unix milliseconds.

export type RewardKind = "random_login" | "birthday" | "winner" | "streak";
export type ByKind = Record<RewardKind, number>;

export interface Config { allowRegister: boolean; maxUploadMb: number; maxImageMb: number }

export interface Account {
  id: number; username: string; nickname: string; email: string; birthday: string;
  admin: boolean; banned: boolean; banReason: string;
  coins: number; logins: number; streak: number; bestStreak: number;
  wins: number; losses: number; battles: number; kills: number; deaths: number;
  createdMs: number; lastLoginMs: number;
  presence?: "offline" | "lobby" | "matching" | "in_room" | "in_battle";
  rewardsByKind?: ByKind;
}

export interface Offer {
  randomLogin: boolean; randomLoginMin: number; randomLoginMax: number;
  birthday: boolean; birthdayAmount: number;
  winner: boolean; winnerAmount: number;
  streak: boolean; streakAmount: number; streakDays: number;
}

export interface Reward {
  id: number; kind: RewardKind; amount: number; balance: number; atMs: number; day: string;
  accountId?: number; username?: string;
}

export interface Me { account: Account; rewardsByKind: ByKind; offer: Offer; newRewards: Reward[] }

export interface Ad { id: number; type: "image" | "text"; title: string; text: string; image: string }
export interface AdminAd extends Ad { imageId: number; sortOrder: number; active: boolean; startMs: number; endMs: number; updatedMs: number }

export interface News { id: number; title: string; body: string; image: string; pinned: boolean; publishMs: number }
export interface AdminNews extends News { imageId: number; published: boolean; updatedMs: number }

export interface Home { imageAds: Ad[]; textAds: Ad[]; news: News[] }

export type FileKind = "image" | "file" | "app";
export interface PublicFile { id: number; name: string; size: number; createdMs: number; url: string }
export interface StoredFile extends PublicFile { kind: FileKind; contentType: string; sha256: string; shared: boolean; uploadedBy: string }

export type Platform = "windows" | "android" | "linux" | "macos" | "ios";
export interface Release {
  id: number; platform: Platform; version: string; notes: string; mandatory: boolean; createdMs: number;
  fileName: string; size: number; sha256: string; url: string;
}
export interface AdminRelease extends Release { fileId: number; published: boolean; downloads: number }

export type FeedbackStatus = "open" | "in_progress" | "closed";
export type FeedbackCategory = "bug" | "suggestion" | "account" | "other";
export interface Feedback {
  id: number; category: FeedbackCategory; title: string; message: string; status: FeedbackStatus;
  reply: string; repliedMs: number; createdMs: number; accountId?: number; username?: string; repliedBy?: string;
}

export interface LoginRow { atMs: number; source: "web" | "game"; ip: string }
export interface Paged<T> { items: T[]; total: number }

export interface RewardSettings {
  randomLoginEnabled: boolean; randomLoginMin: number; randomLoginMax: number;
  birthdayEnabled: boolean; birthdayAmount: number;
  winnerEnabled: boolean; winnerAmount: number; winnerBotsCount: boolean;
  streakEnabled: boolean; streakAmount: number; streakDays: number;
}

export interface DayRow { day: string; logins: number; players: number; battles: number; wins: number; rewardCoins: ByKind; rewardCount: ByKind }
export interface Leader { accountId: number; username: string; nickname: string; battles: number; wins: number; kills: number }
export interface Stats {
  daily: DayRow[]; leaders: Leader[];
  totals: { accounts: number; banned: number; admins: number; coins: number; openFeedback: number };
}
