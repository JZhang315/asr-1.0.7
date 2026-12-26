using System;
using System.Text;
using System.Threading.Tasks;
using Steamworks;
using Wickfall;

/// <summary>
/// Logs in with Steam. Use it in place of WickfallSession. Needs Steamworks.NET and its SteamManager
/// script in the project, and a coordinator started with --auth steam.
/// </summary>
public sealed class SteamWickfallSession : WickfallSession
{
    private const string Identity = "wickfall";  // the coordinator's --steam-identity

    private Callback<GetTicketForWebApiResponse_t> onTicket;
    private HAuthTicket ticket = HAuthTicket.Invalid;
    private TaskCompletionSource<string> waiting;

    protected override ILogin CreateLogin() => new SteamLogin(RequestTicket, SteamFriends.GetPersonaName, ReleaseTicket);

    private Task<string> RequestTicket()
    {
        waiting = new TaskCompletionSource<string>();
        if (!SteamManager.Initialized)
        {
            waiting.SetException(new WickfallException("steam_not_running"));
            return waiting.Task;
        }
        if (onTicket == null) onTicket = Callback<GetTicketForWebApiResponse_t>.Create(OnTicket);
        ReleaseTicket();
        ticket = SteamUser.GetAuthTicketForWebApi(Identity);
        return waiting.Task;
    }

    private void OnTicket(GetTicketForWebApiResponse_t response)
    {
        if (response.m_hAuthTicket != ticket) return;
        if (response.m_eResult != EResult.k_EResultOK)
        {
            waiting.TrySetException(new WickfallException("steam_ticket_failed"));
            return;
        }
        var hex = new StringBuilder(response.m_cubTicket * 2);
        for (int i = 0; i < response.m_cubTicket; i++) hex.Append(response.m_rgubTicket[i].ToString("x2"));
        waiting.TrySetResult(hex.ToString());
    }

    private void ReleaseTicket()
    {
        if (ticket == HAuthTicket.Invalid) return;
        SteamUser.CancelAuthTicket(ticket);
        ticket = HAuthTicket.Invalid;
    }
}
