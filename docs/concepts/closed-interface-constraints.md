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

## Primitive comparison bindings

A generic source interface with one type parameter can explicitly opt its
pure comparison signatures into primitive lowering. For example,

```pipe
public source Interface IDifferent<T> {
    pure bool Differs(T other) intrinsic !=;
}
```

The supported operators are `==` and `!=`. For a primitive witness every
method must have an intrinsic binding, a single operand of the same closed
type and a bool result. The interface cannot inherit other contracts.
Only bool, int and string participate. The method and interface names carry
no intrinsic meaning. A class still implements every signature itself.

For a direct constrained formal receiver, the checker resolves its declared
requirements before replacing the call with the ordinary binary operation.
Conflicting bindings are ambiguous. Primitive calls through local aliases
and arbitrary expression receivers are outside this first slice. There is
no conversion of a primitive into a boxed interface value.
