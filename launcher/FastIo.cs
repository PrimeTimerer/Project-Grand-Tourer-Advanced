// I/O helpers of the one-click setup that make it faster where it was serial: a file copy whose reading, hashing and
// writing overlap, a small in-order job queue (the update packages download several at a time while the installer
// takes them in version order) and a rate / time-left estimate for the progress bar. They know nothing of the
// launcher, so they can be tried on their own with fake files. launcher.ini [Setup] FastIo=0 puts the old serial
// code path back.
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Security.Cryptography;
using System.Threading;

namespace GT6Launcher
{
    public static class FastIo
    {
        // Reading, hashing and writing in three threads over a ring of big blocks (the old loop did the three one after
        // the other: hashing 20 GB of GT.VOL with SHA-256 stood still the disc). The calling thread writes. `hash` may
        // be null; the caller finishes it (TransformFinalBlock). Throws EndOfStreamException when `from` is shorter than
        // `length`, OperationCanceledException when `cancelled` says so, and what a thread met otherwise.
        public static void Copy(Stream from, Stream to, long length, HashAlgorithm hash, Action<long> progress, Func<bool> cancelled)
        {
            const int Block = 8 << 20, Blocks = 6;
            int count = (int)Math.Max(2, Math.Min(Blocks, (length + Block - 1) / Block + 1));
            int size = (int)Math.Min(Block, Math.Max(4096, length));
            var free = new BlockingCollection<byte[]>();
            for (int i = 0; i < count; i++)
                free.Add(new byte[size]);
            var toHash = new BlockingCollection<Chunk>(count);
            var toWrite = new BlockingCollection<Chunk>(count);
            var abort = new CancellationTokenSource();
            Exception error = null;
            object gate = new object();
            Action<Exception> fail = delegate(Exception e)
            {
                lock (gate)
                    if (error == null)
                        error = e;
                abort.Cancel();
            };
            CancellationToken stop = abort.Token;

            var reader = new Thread(delegate()
            {
                try
                {
                    long left = length;
                    while (left > 0)
                    {
                        byte[] buffer = free.Take(stop);
                        int n = from.Read(buffer, 0, (int)Math.Min(buffer.Length, left));
                        if (n <= 0)
                            throw new EndOfStreamException();
                        left -= n;
                        toHash.Add(new Chunk { Data = buffer, Count = n }, stop);
                    }
                }
                catch (OperationCanceledException)
                {
                }
                catch (Exception e)
                {
                    fail(e);
                }
                finally
                {
                    toHash.CompleteAdding();
                }
            }) { IsBackground = true };
            var hasher = new Thread(delegate()
            {
                try
                {
                    foreach (Chunk c in toHash.GetConsumingEnumerable(stop))
                    {
                        if (hash != null)
                            hash.TransformBlock(c.Data, 0, c.Count, null, 0);
                        toWrite.Add(c, stop);
                    }
                }
                catch (OperationCanceledException)
                {
                }
                catch (Exception e)
                {
                    fail(e);
                }
                finally
                {
                    toWrite.CompleteAdding();
                }
            }) { IsBackground = true };
            reader.Start();
            hasher.Start();
            try
            {
                foreach (Chunk c in toWrite.GetConsumingEnumerable(stop))
                {
                    to.Write(c.Data, 0, c.Count);
                    if (progress != null)
                        progress(c.Count);
                    free.Add(c.Data);
                    if (cancelled != null && cancelled())
                    {
                        abort.Cancel();
                        throw new OperationCanceledException();
                    }
                }
            }
            catch (OperationCanceledException)
            {
                abort.Cancel();
            }
            catch (Exception e)
            {
                fail(e);
            }
            reader.Join();
            hasher.Join();
            abort.Dispose();
            if (error != null)
                throw error;
            if (cancelled != null && cancelled())
                throw new OperationCanceledException();
        }

        class Chunk
        {
            public byte[] Data;
            public int Count;
        }

        // "1.23 GB", "456 MB": a byte count in a unit that moves visibly several times a second.
        public static string Bytes(long bytes)
        {
            if (bytes >= 1073741824L)
                return (bytes / 1073741824.0).ToString("0.00") + " GB";
            if (bytes >= 1048576L)
                return (bytes / 1048576.0).ToString("0") + " MB";
            return (bytes / 1024.0).ToString("0") + " KB";
        }

        // "45 MB/s".
        public static string Speed(double bytesPerSecond)
        {
            return Bytes((long)bytesPerSecond) + "/s";
        }

        // Seconds as "12" / "3 12" pieces for the caller to word: returns minutes (0 when under 90 s) and seconds.
        public static void Split(double seconds, out int minutes, out int rest)
        {
            int s = (int)Math.Max(1, Math.Ceiling(seconds));
            if (s < 90)
            {
                minutes = 0;
                rest = s;
            }
            else
            {
                minutes = (s + 30) / 60;
                rest = 0;
            }
        }
    }

    // Bytes per second over the last few seconds (smooth enough to read, quick enough to follow a stall).
    public sealed class Rate
    {
        readonly Queue<KeyValuePair<long, long>> samples = new Queue<KeyValuePair<long, long>>();   // (ms, bytes so far)
        readonly long windowMs;

        public Rate(long windowMs)
        {
            this.windowMs = windowMs;
        }

        public void Add(long nowMs, long bytesSoFar)
        {
            samples.Enqueue(new KeyValuePair<long, long>(nowMs, bytesSoFar));
            while (samples.Count > 2 && nowMs - samples.Peek().Key > windowMs)
                samples.Dequeue();
        }

        public double PerSecond
        {
            get
            {
                if (samples.Count < 2)
                    return 0;
                KeyValuePair<long, long> first = samples.Peek(), last = default(KeyValuePair<long, long>);
                foreach (KeyValuePair<long, long> s in samples)
                    last = s;
                long ms = last.Key - first.Key;
                return ms < 250 ? 0 : (last.Value - first.Value) * 1000.0 / ms;
            }
        }
    }

    // Jobs run by a few threads, taken in the order they are listed, and awaited in that order: the update packages
    // download (and check themselves) in the background while the installer waits for package N, installs it and goes
    // on to N+1. The first job to fail stops the others; the failure is kept for the waiter.
    public sealed class JobQueue
    {
        public sealed class Job
        {
            public string Name;
            public Action<Func<bool>> Work;   // gets "should I stop": the owner's cancel or another job's failure
            internal bool Done;
        }

        readonly List<Job> jobs;
        readonly int workers;
        readonly Func<bool> cancelled;
        readonly object gate = new object();
        readonly List<Thread> threads = new List<Thread>();
        int next;
        int limit;
        bool stopped;
        Exception failure;

        public JobQueue(IList<Job> jobs, int workers, Func<bool> cancelled)
        {
            this.jobs = new List<Job>(jobs);
            this.workers = Math.Max(1, workers);
            this.limit = this.workers;
            this.cancelled = cancelled;
        }

        // ([GT6 0211]) Fewer jobs at a time from now on (the setup does this when downloads time out): half, never below
        // one. The threads above the new number end after the job they are on; returns the new number, 0 when it was 1.
        public int Reduce()
        {
            lock (gate)
            {
                if (limit <= 1)
                    return 0;
                limit = Math.Max(1, limit / 2);
                return limit;
            }
        }

        public Exception Failure
        {
            get { lock (gate) return failure; }
        }

        bool Stopping()
        {
            lock (gate)
                return stopped || failure != null || (cancelled != null && cancelled());
        }

        public void Start()
        {
            for (int i = 0; i < workers && i < jobs.Count; i++)
            {
                int id = i;
                var thread = new Thread(delegate() { Loop(id); }) { IsBackground = true };
                threads.Add(thread);
                thread.Start();
            }
        }

        void Loop(int id)
        {
            while (true)
            {
                Job job;
                lock (gate)
                {
                    if (stopped || failure != null || (cancelled != null && cancelled()) || next >= jobs.Count || id >= limit)
                        return;
                    job = jobs[next++];
                }
                try
                {
                    job.Work(Stopping);
                    lock (gate)
                    {
                        job.Done = true;
                        Monitor.PulseAll(gate);
                    }
                }
                catch (Exception e)
                {
                    lock (gate)
                    {
                        if (failure == null && !(e is OperationCanceledException))
                            failure = e;
                        Monitor.PulseAll(gate);
                    }
                    return;
                }
            }
        }

        // True when job `index` is done; false after `ms` without it, or when the queue failed or was stopped (the caller
        // looks at Failure and its own cancel flag).
        public bool WaitFor(int index, int ms)
        {
            lock (gate)
            {
                if (jobs[index].Done)
                    return true;
                if (failure == null && !stopped)
                    Monitor.Wait(gate, ms);
                return jobs[index].Done;
            }
        }

        public bool AllDone
        {
            get
            {
                lock (gate)
                    return jobs.TrueForAll(j => j.Done);
            }
        }

        // No new job starts; running ones see "stop" and end. Waits for the threads (a short while).
        public void Stop()
        {
            lock (gate)
                stopped = true;
            var until = DateTime.UtcNow.AddSeconds(15);   // one limit for all of them
            foreach (Thread t in threads)
                t.Join(Math.Max(0, (int)(until - DateTime.UtcNow).TotalMilliseconds));
        }
    }
}
