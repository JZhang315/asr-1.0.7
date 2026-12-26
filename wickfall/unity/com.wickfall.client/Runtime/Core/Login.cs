using System;
using System.Threading.Tasks;

namespace Wickfall
{
    /// <summary>How a <see cref="Session"/> proves who the player is. Used again on every reconnect.</summary>
    public interface ILogin
    {
        /// <summary>Whether the player can go straight in, without choosing a name first.</summary>
        bool HasAccount { get; }
        Task LogIn(CoordinatorClient client, string nameForNewAccount);
    }

    /// <summary>For servers started with --auth dev: a saved token is the account.</summary>
    public sealed class SavedTokenLogin : ILogin
    {
        private readonly Func<string> load;
        private readonly Action<string> save;

        /// <param name="load">Returns the saved token, or null.</param>
        /// <param name="save">Stores a new one. It gives full access to the account.</param>
        public SavedTokenLogin(Func<string> load, Action<string> save)
        {
            this.load = load;
            this.save = save;
        }

        public bool HasAccount => !string.IsNullOrEmpty(load());

        public async Task LogIn(CoordinatorClient client, string nameForNewAccount)
        {
            string token = load();
            if (!string.IsNullOrEmpty(token))
            {
                await client.Resume(token);
                return;
            }
            await client.CreateAccount(nameForNewAccount);
            save(client.NewToken);
        }
    }

    /// <summary>For servers started with --auth steam. The Steam sample shows how to get tickets.</summary>
    public sealed class SteamLogin : ILogin
    {
        private readonly Func<Task<string>> requestTicket;
        private readonly Func<string> personaName;
        private readonly Action releaseTicket;

        /// <param name="requestTicket">
        /// Gets a fresh ticket from GetAuthTicketForWebApi, in hexadecimal. Must complete on the thread
        /// that polls the session, as Steam's callbacks do in Unity.
        /// </param>
        /// <param name="personaName">Names a new account; unusual characters are dropped.</param>
        /// <param name="releaseTicket">Cancels the ticket once the server has checked it.</param>
        public SteamLogin(Func<Task<string>> requestTicket, Func<string> personaName, Action releaseTicket = null)
        {
            this.requestTicket = requestTicket;
            this.personaName = personaName;
            this.releaseTicket = releaseTicket;
        }

        public bool HasAccount => true;

        public async Task LogIn(CoordinatorClient client, string nameForNewAccount)
        {
            try
            {
                await client.LogInWithSteam(await requestTicket(), personaName());
            }
            finally
            {
                releaseTicket?.Invoke();
            }
        }
    }
}
