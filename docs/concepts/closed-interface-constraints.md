# Closed source interfaces and method constraints

Declare a reusable contract in a source module. The host-service interface
protocol is separate. Generic source interfaces accept type parameters on
the interface, ordinary method signatures and source interface bases.

```pipe
public source Interface IReader<T> {
    pure T Read();
}
```

Implement the closed contract explicitly on an ordinary class. An unrelated
class with the same method signature does not satisfy the requirement.

```pipe
public Class Answer : IReader<int> {
    public pure int Read() => 42;
}
```

A method lists its requirements after its parameters. Comma-separated
contracts all apply. Use a separate where clause for each parameter.

```pipe
public Class Readings {
    public static pure int Read<T>(T item) where T : IReader<int> {
        return item.Read();
    }
}
```

The linker resolves names at the declaration. The normalizer substitutes
explicit type arguments and shares closed types under the same type,
declaration, nesting and specialization budgets as generic records.
The checker validates exact class implementations, including visibility,
effects and result types, before checking nominal satisfaction. A failed
specialization points at the application. A valid class call uses ordinary
closed dispatch, including virtual semantics where applicable.

Like existing generic methods, bodies are checked upon specialization.
A where clause adds obligations to that model. It does not provide
inference, generic classes, generic virtual slots, variance, default
construction or independent type checking of an unused method body.
