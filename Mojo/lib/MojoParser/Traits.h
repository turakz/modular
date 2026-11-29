//===----------------------------------------------------------------------===//
// Copyright (c) 2026, Modular Inc. All rights reserved.
//
// Licensed under the Apache License v2.0 with LLVM Exceptions:
// https://llvm.org/LICENSE.txt
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//===----------------------------------------------------------------------===//

#ifndef KGEN_MOJOPARSER_TRAITS_H
#define KGEN_MOJOPARSER_TRAITS_H

#include "Mojo/LITDialect/LITOps.h"
#include "Mojo/MojoParser/ASTDecl.h"
#include "Support/LLVMCompilerForwardDecls.h"
#include "llvm/ADT/BitVector.h"

namespace M::KGEN {
class GetWitnessAttr;
} // namespace M::KGEN

namespace M::KGEN::LIT {
class ASTDecl;
class SharedState;
class FnTypeGeneratorType;
class MojoInflightDiag;

/// Check conformance of a struct against a given trait decl, build the
/// conformance op along the way. Inherited methods are not checked, so to
/// verify full conformance of an inheriting trait decl, its full ancestor chain
/// of decls must also be checked here too. This logic is left for the caller so
/// optimizations is possible when the struct is already known to conform to
/// certain ancestors. On success, the `ConformanceOp` will be populated.
LogicalResult verifyAndBuildConformance(ASTDecl &structDecl,
                                        TraitSymbolAttr parent,
                                        std::optional<MojoInflightDiag> &diag,
                                        ConformanceOp op,
                                        ASTDecl &conformanceDecl);

/// Canonicalize the list of symbols that form a trait composition.
void canonicalizeTraitCompositionSymbols(
    SharedState &shared, SmallVectorImpl<TraitSymbolAttr> &symbols);

/// Canonicalize the list of symbols that form a trait composition, but also
/// take constraints into account, `symbolConstraints` maps each symbol in the
/// provided `symbols` vector to its constraints.
SmallVector<ConstraintAttr> canonicalizeTraitSymbolsAndConstraints(
    SharedState &shared, SmallVectorImpl<TraitSymbolAttr> &symbols,
    const DenseMap<TraitSymbolAttr, ConstraintAttr> &symbolConstraints);

/// Reduce the list of trait composition symbols to the minimal set of symbols
/// that still implies the original trait composition.
SmallVector<TraitSymbolAttr>
reduceTraitCompositionSymbols(SharedState &shared,
                              ArrayRef<TraitSymbolAttr> symbols);

/// An element of a trait list that another element already implies.
struct RedundantTrait {
  /// The element's position in the trait list, which is in source order.
  size_t position;
  /// The redundant trait, e.g. `Copyable`.
  TraitSymbolAttr traitSymbol;
  /// The trait elsewhere in the conformance list or composition that already
  /// implies `traitSymbol`, e.g. `ImplicitlyCopyable`.
  TraitSymbolAttr impliedBy;
};

/// Finds the redundant elements of a trait list, such as the entries of a
/// conformance list or the operands of a `&` composition. `traitList` is in
/// source order, and each element holds the traits it resolves to: one for a
/// trait, several for a composition like `Copyable & Hashable` or an alias of
/// one like `KeyElement`.
///
/// For example, `Copyable, Movable, ImplicitlyCopyable` gives
/// `{0, Copyable, ImplicitlyCopyable}` and `{1, Movable, Copyable}`.
///
/// An element that holds several traits is never redundant itself, but its
/// traits can make other elements redundant. Of two elements that hold the
/// same single trait, only the later one is redundant.
SmallVector<RedundantTrait>
findRedundantTraits(SharedState &shared,
                    ArrayRef<SmallVector<TraitSymbolAttr>> traitList);

/// Where one entry of a trait list sits in the source.
struct TraitListEntry {
  /// The entry's first character.
  SMLoc start;
  /// Just past the entry, including any `where` clause.
  SMLoc end;
  /// Just past the separator that follows the entry, if it has its own.
  SMLoc separatorEnd;
};

/// Returns, for each entry marked in `isRemoved`, the range a fix-it should
/// remove: the entry along with one neighbouring separator, chosen so that the
/// ranges never overlap. Unmarked entries get an empty range. `entries` is in
/// source order. When `hasTrailingSeparator` is true, every entry has a
/// separator of its own, so each is removed with just that.
SmallVector<SourceRange> getRemovalRanges(ArrayRef<TraitListEntry> entries,
                                          const llvm::BitVector &isRemoved,
                                          bool hasTrailingSeparator);

/// Warns at `loc` that `redundantTrait` is already implied, with a fix-it that
/// removes `fixItRange` if it is valid.
void warnRedundantTrait(SharedState &shared, SMLoc loc,
                        const RedundantTrait &redundantTrait,
                        SourceRange fixItRange);

/// Return the universal parametric closure trait symbol of a trait composition,
/// or null if `trait` is null or contains no such symbol.
///
/// FIXME: what if there are multiple closure traits? We need to be more clever
/// to line them up.
TraitSymbolAttr extractClosureSymbol(SharedState &shared, TraitType trait);

/// Given a type expression and scope-level assumptions, compute the effective
/// trait bound implied by any `conforms_to(type, Trait)` constraints.
TraitType getTraitBoundFromAssumptions(TypedAttr typeAttr, SharedState &shared,
                                       ArrayRef<ConstraintAttr> assumptions);

/// Fuse one or more constraints on the same symbol into a single constraint. A
/// single constraint is returned unchanged; multiple constraints are conjoined
/// -- their propositions are combined with `and` and their locations are fused
/// into a `FusedLoc`. The user message is dropped when fusing more than one,
/// since no single message describes a conjunction (see the definition for why
/// that drop is unobservable today).
ConstraintAttr fuseConstraints(SharedState &shared,
                               ArrayRef<ConstraintAttr> constraints);

/// Merge two meta-type values `typeA` and `typeB` into a single meta-type whose
/// trait bound is the common (intersection) bound of the two inputs.
/// Assumption: TypeA and TypeB must be the first level meta type, i.e., either
/// a trait type or a struct meta type.
Type mergeTwoMetaTypeBounds(SharedState &shared, ASTType typeA, ASTType typeB);

FnTypeGeneratorType specializeSignature(FnTypeGeneratorType traitFnSignature,
                                        ASTType newSelfType,
                                        DeclResolver &declResolver);

/// Emit a GetWitnessAttr that fetches a unique trait requirement if a type
/// conforms to it. The entry must be unique (non-overloaded) within the trait.
/// The GetWitnessAttr may be immediately evaluated if the type-value was
/// already resolved. If the type does not conform to the trait, returns an
/// empty TypedAttr.
FailureOr<TypedAttr> getUniqueWitnessForTypeIfConforms(
    SharedState &shared, ASTType type, TraitType trait, StringRef entryName,
    ArrayRef<ConstraintAttr> callerAssumptions, SMLoc errorLoc);

/// Populate a ParameterEvaluator with the bindings from a trait symbol. Returns
/// std::nullopt if the trait symbol has no param values (the common case before
/// we expose parametric trait support to users).
std::optional<ParameterEvaluator>
populateTraitBindingEvaluator(TraitSymbolAttr traitSymbol, SharedState &shared);
} // namespace M::KGEN::LIT

#endif // KGEN_MOJOPARSER_TRAITS_H
