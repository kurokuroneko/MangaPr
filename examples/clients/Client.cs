// SPDX-License-Identifier: AGPL-3.0-only
using System.Diagnostics;
using System.Text;
using System.Text.Json;

// Call from a worker, or await each request from your UI thread. One request at a time.
using var worker = Process.Start(new ProcessStartInfo {
    FileName = Path.GetFullPath(args[0]), ArgumentList = { "stdio" },
    UseShellExecute = false, CreateNoWindow = true,
    RedirectStandardInput = true, StandardInputEncoding = new UTF8Encoding(false),
    RedirectStandardOutput = true, StandardOutputEncoding = Encoding.UTF8
    // stderr is inherited. If redirected, continuously drain it on a separate task.
})!;
async Task<JsonElement> Call(object job) {
    await worker.StandardInput.WriteLineAsync(JsonSerializer.Serialize(job));
    await worker.StandardInput.FlushAsync();
    string line = await worker.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(60))
        ?? throw new EndOfStreamException();
    using var doc = JsonDocument.Parse(line);
    var reply = doc.RootElement;
    if (!reply.GetProperty("ok").GetBoolean())
        throw new InvalidOperationException(reply.GetProperty("error").ToString());
    return reply.GetProperty("result").Clone();
}
try {
    var info = await Call(new { command = "schema" });
    if (info.GetProperty("protocol_version").GetInt32() != 1)
        throw new NotSupportedException();
    var edit = await Call(new { command = "reorder", pages = 16,
        moves = new[] { new { pages = "2,5", to = 4 } } });
    var plan = await Call(new { command = "plan", pages = 16, detail = "all",
        order = edit.GetProperty("order"), imposition = "signature" });
    foreach (var batch in plan.GetProperty("batches").EnumerateArray())
        foreach (var sheet in batch.GetProperty("items").EnumerateArray())
            Console.WriteLine("Sheet {0} front sources {1}", sheet.GetProperty("sheet"),
                string.Join(", ", sheet.GetProperty("front").EnumerateArray()
                    .Select(c => c.GetProperty("source").GetRawText())));
    worker.StandardInput.Close();
    await worker.WaitForExitAsync();
    if (worker.ExitCode != 0) throw new IOException("Worker failed");
} finally {
    if (!worker.HasExited) worker.Kill(entireProcessTree: true);
}
