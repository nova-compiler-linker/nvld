    // NVLD N1: only regular fixed-size AMD64 static runs without SECTIONS.
    auto n1Settings = nvld::lld_adapter::environmentSettings();
    if (!n1Settings)
      ErrAlways(ctx) << "NVLD N1: invalid environment configuration";
    const bool n1Context = n1Settings && !hasSectionsCommand &&
        ctx.arg.ekind == ELF64LEKind && ctx.arg.emachine == EM_X86_64 &&
        !ctx.arg.relocatable && !ctx.arg.isPic && ctx.sharedFiles.empty() &&
        (sec->flags & SHF_ALLOC) && !(sec->flags & (SHF_TLS | SHF_LINK_ORDER));
    auto n1Eligible = [&](InputSection *input) {
      return input->kind() == SectionBase::Regular && input->partition == 1 &&
          input->getParent() == sec && (input->flags & SHF_ALLOC) &&
          !(input->flags & (SHF_TLS | SHF_LINK_ORDER | SHF_MERGE |
                            SHF_STRINGS | SHF_COMPRESSED)) &&
          (input->type == SHT_PROGBITS || input->type == SHT_NOBITS);
    };
    size_t n1Skip = 0;
    for (size_t n1Index = 0; n1Index < sections.size();) {
      InputSection *isec = sections[n1Index];
      if (n1Context && n1Index >= n1Skip && n1Eligible(isec) &&
          n1Settings.value().scan.mode != nvld::algorithms::ScanOptions::Mode::Off) {
        size_t end = n1Index;
        std::vector<nvld::lld_adapter::Input> run;
        while (end < sections.size() && n1Eligible(sections[end])) {
          InputSection *input = sections[end++];
          run.push_back({input->addralign, input->getSize(), &input->outSecOff});
        }
        auto placement = nvld::lld_adapter::assignRun(
            run, sec->addr, dot, n1Settings.value(), ctx.arg.threadCount);
        if (n1Settings.value().trace)
          llvm::errs() << nvld::lld_adapter::traceLine(placement) << '\n';
        if (placement.applied) {
          const uint64_t before = dot;
          dot = placement.endDot;
          expandOutputSection(dot - before);
          n1Index = end;
          continue;
        }
        n1Skip = end;
      }
      ++n1Index;
