// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Copyright (c) 2026 Jonathan "Geenz" Goodman
// This file is part of the Entropy Core project.

// Build with ENTROPY_BUILD_EXAMPLES and ENTROPY_BUILD_C_API_SHARED, then run
// ctest -R EntropyCore.CSharpExample against the generated bindings.

using entropy_core;
using System;
using System.Threading;

public static class Program {
    private const int ContractCount = 8;
    private const int ValueCount = 1000;
    private const long TimeoutMilliseconds = 10000;

    public static int Main() {
        using var config = new WorkServiceConfig { ThreadCount = 4 };
        using var service = new WorkService(config);
        using var group = new WorkContractGroup(64, "CSharpExample", 0);
        service.AddWorkContractGroup(group);
        service.Start();
        try {
            RunContracts(service, group);
            RunGraph(group);
        }
        finally {
            service.Stop();
            service.RemoveWorkContractGroup(group);
        }
        return 0;
    }

    private static void RunContracts(WorkService service, WorkContractGroup group) {
        var squares = new int[ContractCount];
        var handles = new WorkContractHandle[ContractCount];
        try {
            for (int i = 0; i < handles.Length; ++i) {
                int slot = i;
                handles[i] = group.CreateContract(() => squares[slot] = (slot + 1) * (slot + 1),
                                                   ExecutionType.AnyThread, 0);
                Require(handles[i].Schedule() == ScheduleResult.Scheduled, "background scheduling");
            }
            group.Wait();
            for (int i = 0; i < handles.Length; ++i) {
                Require(squares[i] == (i + 1) * (i + 1), "background result");
                Console.WriteLine($"square({i + 1}) = {squares[i]}");
            }

            int ranOnMainThread = 0;
            using var main = group.CreateContract(() => ranOnMainThread = Thread.CurrentThread.ManagedThreadId,
                                                  ExecutionType.MainThread, 0);
            Require(main.Schedule() == ScheduleResult.Scheduled, "main-thread scheduling");
            Require(service.ExecuteMainThreadWork(group, 1) == 1 &&
                    ranOnMainThread == Thread.CurrentThread.ManagedThreadId, "main-thread dispatch");
        }
        finally {
            foreach (var handle in handles) {
                handle?.Dispose();
            }
        }
    }

    private static void RunGraph(WorkContractGroup group) {
        var values = new int[ValueCount];
        long lowSum = 0, highSum = 0, total = 0;
        using var graph = new WorkGraph(group);
        using var load = graph.AddNode(() => {
            for (int i = 0; i < values.Length; ++i) {
                values[i] = i + 1;
            }
        }, "load", null, ExecutionType.AnyThread, 0);
        using var low = graph.AddNode(() => Interlocked.Exchange(ref lowSum, SumRange(values, 0, ValueCount / 2)),
                                      "sum-low", null, ExecutionType.AnyThread, 0);
        using var high = graph.AddNode(() => Interlocked.Exchange(ref highSum, SumRange(values, ValueCount / 2, ValueCount)),
                                       "sum-high", null, ExecutionType.AnyThread, 0);
        using var merge = graph.AddNode(() => total = Interlocked.Read(ref lowSum) + Interlocked.Read(ref highSum),
                                        "merge", null, ExecutionType.AnyThread, 0);
        graph.AddDependency(load, low);
        graph.AddDependency(load, high);
        graph.AddDependency(low, merge);
        graph.AddDependency(high, merge);
        graph.Execute();
        using var result = graph.Wait();
        Require(result.AllCompleted && result.CompletedCount == 4 && result.FailedCount == 0, "graph completion");
        Require(total == (long)ValueCount * (ValueCount + 1) / 2, "graph result");
        Console.WriteLine($"sum of 1..{ValueCount} = {total}");
        try {
            graph.Execute();
        }
        catch (Exception error) {
            Console.WriteLine(error.Message);
            return;
        }
        throw new InvalidOperationException("The graph accepted a second execution.");
    }

    // The host supplies a configured filesystem and its worker service.
    // Keep each operation alive while using its Value() or Error() proxy.
    public static void RunFileSystem(FileSystemService files, WorkService workers) {
        byte[] expected = { 0, 1, 127, 128, 255 };
        using var readOptions = new ReadOptions();
        using var writeOptions = new WriteOptions();
        using var input = new UnsignedCharVector(expected);
        files.Load();
        files.Start();
        try {
            using var folder = files.CreateFolder("memory://documents");
            Require(folder.Wait(TimeoutMilliseconds) && folder.Status() == OperationStatus.Complete, "create folder");
            using var write = files.WriteFile("memory://document", input, writeOptions);
            Require(write.Wait(TimeoutMilliseconds) && write.Status() == OperationStatus.Complete &&
                    write.Value() == (ulong)expected.Length, "write length");
            using var read = files.ReadFile("memory://document", readOptions);
            Require(read.Wait(TimeoutMilliseconds) && read.Status() == OperationStatus.Complete, "read");
            using var data = read.Value();
            Require(data.ToArray().AsSpan().SequenceEqual(expected), "binary read round trip");

            using var missing = files.ReadFile("memory://missing", readOptions);
            Require(missing.Wait(TimeoutMilliseconds) && missing.Status() == OperationStatus.Failed, "missing file status");
            using var error = missing.Error();
            Require(error.Code == FileError.FileNotFound, "missing file error");

            using var opened = files.OpenWrite("memory://stream-document", writeOptions);
            Require(opened.Wait(TimeoutMilliseconds) && opened.Status() == OperationStatus.Complete, "open stream");
            using var stream = opened.Value();
            using var chunk = stream.Write(input);
            Require(chunk.Wait(TimeoutMilliseconds) && chunk.Status() == OperationStatus.Complete &&
                    chunk.Value() == (ulong)expected.Length, "stream write");
            using var finished = stream.Finish();
            Require(finished.Wait(TimeoutMilliseconds) && finished.Status() == OperationStatus.Complete, "finish stream");
            using var streamed = files.ReadFile("memory://stream-document", readOptions);
            Require(streamed.Wait(TimeoutMilliseconds) && streamed.Status() == OperationStatus.Complete, "read streamed file");
            using var streamedData = streamed.Value();
            Require(streamedData.ToArray().AsSpan().SequenceEqual(expected), "stream bytes");

            workers.Stop();
            try {
                using var pending = files.ReadFile("memory://document", readOptions);
                files.Stop();
                Require(pending.Wait(TimeoutMilliseconds) && pending.Status() == OperationStatus.Cancelled, "shutdown");
                using var stopped = files.ReadFile("memory://document", readOptions);
                Require(stopped.Wait(TimeoutMilliseconds) && stopped.Status() == OperationStatus.Cancelled, "read after shutdown");
            }
            finally {
                workers.Start();
            }
        }
        finally {
            files.Stop();
            files.Unload();
        }
    }

    private static void Require(bool condition, string message) {
        if (!condition) {
            throw new InvalidOperationException(message);
        }
    }

    private static long SumRange(int[] values, int begin, int end) {
        long sum = 0;

        for (int index = begin; index < end; ++index) {
            sum += values[index];
        }

        return sum;
    }
}
